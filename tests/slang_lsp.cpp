#include "Check.hpp"
#include <Alpha/Json/Json.hpp>
#include <algorithm>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <sstream>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <process.h>
#else
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {
using namespace Alpha::Json;
namespace fs = std::filesystem;

std::string readFile(const fs::path& path) {
    std::ifstream input(path);
    CHECK(input);
    return {std::istreambuf_iterator<char>(input), {}};
}

std::string uri(const fs::path& path) {
    std::string result = "file://";
#ifdef _WIN32
    result += '/';
#endif
    constexpr auto digits = "0123456789ABCDEF";
    for (unsigned char c : path.generic_string()) {
        if (std::isalnum(c) || std::string_view("/:-._~").contains(c))
            result += c;
        else {
            result += '%';
            result += digits[c >> 4];
            result += digits[c & 15];
        }
    }
    return result;
}

template <class T> const T& as(const Value& value) {
    auto* p = value.getIf<T>();
    CHECK(p);
    return *p;
}
const Value& get(const Value& value, std::string_view key) {
    auto* child = value.find(key);
    CHECK(child);
    return *child;
}

struct Server {
    FILE *input{}, *output{};
    Codec json;
    Value settings;
#ifdef _WIN32
    intptr_t pid{};
#else
    pid_t pid{};
#endif
    explicit Server(const char* binary) {
        int in[2], out[2];
#ifdef _WIN32
        CHECK(!_pipe(in, 4096, _O_BINARY | _O_NOINHERIT) && !_pipe(out, 4096, _O_BINARY | _O_NOINHERIT));
        int savedIn = _dup(0), savedOut = _dup(1);
        CHECK(!_dup2(in[0], 0) && !_dup2(out[1], 1));
        pid = _spawnl(_P_NOWAIT, binary, binary, nullptr);
        CHECK(pid != -1);
        CHECK(!_dup2(savedIn, 0) && !_dup2(savedOut, 1));
        _close(savedIn);
        _close(savedOut);
        _close(in[0]);
        _close(out[1]);
        input = _fdopen(in[1], "wb");
        output = _fdopen(out[0], "rb");
#else
        CHECK(!pipe(in) && !pipe(out));
        pid = fork();
        CHECK(pid >= 0);
        if (!pid) {
            if (dup2(in[0], 0) < 0 || dup2(out[1], 1) < 0) _exit(126);
            close(in[0]);
            close(in[1]);
            close(out[0]);
            close(out[1]);
            execl(binary, binary, nullptr);
            _exit(127);
        }
        close(in[0]);
        close(out[1]);
        input = fdopen(in[1], "wb");
        output = fdopen(out[0], "rb");
#endif
        CHECK(input && output);
        settings = MUST(json.parse(readFile(".vscode/settings.json")));
        auto& map = *settings.getIf<Object>();
        map.try_emplace("slang.searchInAllWorkspaceDirectories", true);
        constexpr std::string_view prefix = "${workspaceFolder}";
        for (auto& path : *map.at("slang.additionalSearchPaths").getIf<Array>()) {
            auto& str = *path.getIf<std::string>();
            if (str.starts_with(prefix)) str.replace(0, prefix.size(), fs::current_path().generic_string());
        }
    }
    ~Server() {
        std::fclose(input);
        std::fclose(output);
        int status{};
#ifdef _WIN32
        CHECK(_cwait(&status, pid, 0) != -1 && !status);
#else
        CHECK(waitpid(pid, &status, 0) == pid && !status);
#endif
    }
    void send(Object data) {
        data.emplace("jsonrpc", "2.0");
        auto text = MUST(json.serialize(data));
        std::fprintf(input, "Content-Length: %zu\r\n\r\n", text.size());
        CHECK(std::fwrite(text.data(), 1, text.size(), input) == text.size());
        CHECK(!std::fflush(input));
    }
    Value receive(int id, std::string_view document = {}) {
        for (;;) {
            char line[512];
            size_t size = 0;
            for (;;) {
                CHECK(std::fgets(line, sizeof(line), output));
                if (std::string_view(line) == "\r\n") break;
                std::sscanf(line, "Content-Length: %zu", &size);
            }
            CHECK(size && size <= 16 * 1024 * 1024);
            std::string data(size, 0);
            CHECK(std::fread(data.data(), 1, size, output) == size);
            auto msg = MUST(json.parse(data));
            auto* method = msg.find("method");
            auto* number = msg.find("id");
            if (!method && number && *number == Value(id)) return get(msg, "result");
            if (!method) continue;
            if (*method == Value("textDocument/publishDiagnostics") && !id) {
                auto& params = get(msg, "params");
                if (get(params, "uri") == Value(document)) return get(params, "diagnostics");
            }
            if (number) {
                Value result;
                if (*method == Value("workspace/configuration")) {
                    Array values;
                    for (auto& item : as<Array>(get(get(msg, "params"), "items"))) {
                        auto* value = settings.find(as<std::string>(get(item, "section")));
                        values.push_back(value ? *value : Value{});
                    }
                    result = std::move(values);
                }
                send({{"id", *number}, {"result", result}});
            }
        }
    }
    Value request(int id, const char* method, Object params = {}) {
        send({{"id", id}, {"method", method}, {"params", std::move(params)}});
        return receive(id);
    }
};
}

int main(int argc, char** argv) {
    CHECK(argc == 2);
    Server server(argv[1]);
    auto root = fs::current_path();
    auto file = root / "assets/shaders/fxaa.slang";
    auto source = readFile(file);
    auto name = uri(file);
    Object document{{"uri", name}};
    server.request(1, "initialize",
                   {{"rootUri", uri(root)},
                    {"capabilities", Object{{"workspace", Object{{"configuration", true}}}}},
                    {"workspaceFolders", Array{Object{{"uri", uri(root)}, {"name", root.filename().string()}}}}});
    server.send({{"method", "initialized"}, {"params", Object{}}});
    server.send({{"method", "textDocument/didOpen"},
                 {"params", Object{{"textDocument", Object{{"uri", name},
                                                           {"languageId", "slang"},
                                                           {"version", 1},
                                                           {"text", "#error probe\n" + source}}}}}});
    CHECK(MUST(server.json.serialize(server.receive(0, name))).contains("probe"));
    auto position = [](size_t line, size_t column) { return Object{{"line", line}, {"character", column}}; };
    auto erase = [&](int version, Object start, Object end) {
        Object range{{"start", start}, {"end", end}};
        Object params{{"textDocument", Object{{"uri", name}, {"version", version}}},
                      {"contentChanges", Array{Object{{"range", range}, {"text", ""}}}}};
        server.send({{"method", "textDocument/didChange"}, {"params", params}});
    };
    erase(2, position(0, 0), position(1, 0));
    auto diagnostics = server.receive(0, name);
    for (const auto& item : as<Array>(diagnostics))
        CHECK(get(item, "severity") != Value(1));
    auto start = source.find("albedo.Sample");
    CHECK(start != source.npos);
    auto line = std::count(source.begin(), source.begin() + start, '\n');
    auto first = source.rfind('\n', start) + 1;
    Object params{{"textDocument", document}, {"position", position(line, start - first + 1)}};
    auto hover = MUST(server.json.serialize(server.request(2, "textDocument/hover", params)));
    CHECK(hover.contains("Sampler2D") && hover.contains("albedo"));
    CHECK(MUST(server.json.serialize(server.request(3, "textDocument/definition", params)))
              .contains("AlphaEngine.slangh"));
    params["context"] = Object{{"triggerKind", 1}};
    auto complete = [&](int id, std::initializer_list<const char*> required) {
        auto list = server.request(id, "textDocument/completion", params);
        auto& items = as<Array>(list.find("items") ? get(list, "items") : list);
        for (auto label : required)
            CHECK(std::ranges::any_of(items, [&](auto& item) { return get(item, "label") == Value(label); }));
    };
    complete(4, {"albedo", "alphaNormal", "alphaPosition", "alphaFragCoord", "alphaSrgb", "AlphaVertex"});
    auto cursor = position(line, start - first + 7);
    erase(3, cursor, position(line, source.find('\n', start) - first));
    params["position"] = cursor;
    complete(5, {"Sample", "SampleLevel", "SampleGrad"});
    server.request(6, "shutdown");
    server.send({{"method", "exit"}, {"params", Object{}}});
}
