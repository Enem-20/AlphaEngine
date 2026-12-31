#include "Check.hpp"
#include "../src/tools/editor/code/ClangdJobs.hpp"
#include "../src/tools/editor/code/LspClient.hpp"
#include "../src/tools/editor/code/LspProtocol.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <fstream>
#include <thread>

#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#endif

namespace {
using namespace Editor;
using namespace std::chrono_literals;
namespace fs = std::filesystem;

static_assert(automaticClangdJobs({0, 32768}) == 1);
static_assert(automaticClangdJobs({32, 0}) == 1);
static_assert(automaticClangdJobs({16, 4095}) == 1);
static_assert(automaticClangdJobs({16, 4096}) == 2);
static_assert(automaticClangdJobs({16, 8192}) == 3);
static_assert(automaticClangdJobs({16, 12288}) == 4);
static_assert(automaticClangdJobs({16, 16384}) == 5);
static_assert(automaticClangdJobs({32, 20480}) == 6);
static_assert(automaticClangdJobs({128, 524288}) == 6);
static_assert(automaticClangdJobs({1, 32768}) == 1);
static_assert(automaticClangdJobs({5, 32768}) == 2);

void set(const char* name, const char* value) {
#if defined(_WIN32)
    CHECK(!_putenv_s(name, value ? value : ""));
#else
    CHECK(!(value ? setenv(name, value, 1) : unsetenv(name)));
#endif
}

std::string_view get(const char* name) {
    auto value = std::getenv(name);
    return value ? value : "";
}

void waitFor(auto&& done) {
    auto deadline = std::chrono::steady_clock::now() + 5s;
    while (!done()) {
        CHECK(std::chrono::steady_clock::now() < deadline);
        std::this_thread::sleep_for(2ms);
    }
}

void builtinChecks() {
    set("ALPHA_CLANGD", nullptr);
    const auto root = fs::temp_directory_path() / ("AlphaCpp-" + std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count()));
    CHECK(fs::create_directories(root / "src"));
    CHECK(fs::create_directory(root / "build"));
    const auto file = root / "src/main.cpp";
    const auto header = root / "src/Move.hpp";
    std::ofstream(header) << "struct Move { int speed; };\n";
    std::ofstream(root / "build/ignore.cpp") << "class Move {};\n";
    std::ofstream(file) << "class Move {};\n";
    CHECK(builtinCpp() && lspServer(LspLanguage::Cpp, root).executable.empty());
    LspClient client;
    client.start(LspLanguage::Cpp, root, root / "build");
    CHECK(client.ready() && !client.failed() && !client.indexing() && !client.takeHintRefresh());
    CHECK(client.supports(LspAction::Definition) && !client.supports(LspAction::Rename));
    auto request = [&](LspAction action, LspPosition pos, std::string prefix = {}) {
        client.request(action, pos, prefix);
        std::optional<LspClient::Reply> reply;
        waitFor([&] { reply = client.poll(); return reply.has_value(); });
        CHECK(reply->action == action);
        return std::move(*reply);
    };
    const std::string source = "/* 😀 */ Move m; // Move\nvoid advance(int step) {}\n"
                               "void run() { advance(2); }\nconst char* text = R\"(Move)\";\n";
    client.sync(file, source, true);
    CHECK(client.diagnostics().empty() && !client.takeSemantics()->empty());
    auto move = lspPosition(source, source.find("Move"));
    auto defs = request(LspAction::Definition, move);
    CHECK(defs.targets.size() == 1 && defs.targets[0].path == header);
    auto refs = request(LspAction::References, move);
    CHECK(refs.targets.size() == 2 && refs.targets[0].range.start == move && move.character == 9);
    CHECK(request(LspAction::Signature, {2, 21}).help.contains("advance(int step)"));
    CHECK(request(LspAction::Hover, {2, 15}).help.contains("advance(int step)"));
    auto choices = request(LspAction::Completion, {2, 16}, "adv").choices;
    CHECK(choices.size() == 1 && choices.front().text == "advance");
    CHECK(!request(LspAction::Rename, move, "Other").error.empty());
    CHECK(!request(LspAction::Hover, {999, 0}).error.empty());
    client.sync(header, "struct Other {};", false);
    CHECK(request(LspAction::Definition, move).targets.empty());
    client.retain({file});
    client.request(LspAction::References, move);
    client.cancel(LspAction::References);
    CHECK(!client.poll());
    client.sync(file, "int main() {", true);
    CHECK(!client.diagnostics().empty());
    client.invalidate();
    CHECK(client.diagnostics().empty() && !client.takeSemantics());
    client.sync(file, "void advance(); //" + std::string(300, 'x') + "😀", true);
    CHECK(request(LspAction::Hover, {0, 6}).help == "void advance(); //" + std::string(300, 'x'));
    client.sync(file, std::string(1024 * 1024 + 1, 'a'), true);
    CHECK(client.status().contains("partial") && client.diagnostics().empty());
    client.stop();
    CHECK(!client.ready() && !fs::exists(root / "build/.alpha-clangd"));
    fs::remove_all(root);
}

void sendPacket(std::string_view packet) {
    std::printf("Content-Length: %zu\r\n\r\n%.*s", packet.size(), int(packet.size()), packet.data());
    std::fflush(stdout);
}

void serveRequests() {
    using namespace Editor::Lsp;
    Codec codec;
    bool parsed{};
    bool changed{};
    int stale{};
    unsigned highlights{};
    auto highlight = [&](int id, int kind) {
        Object result{{"data", Array{0, 2, 8, kind, 1}}};
        sendPacket(*codec.serialize(Object{{"jsonrpc", "2.0"}, {"id", id}, {"result", std::move(result)}}));
    };
    std::size_t length{};
    while (std::scanf("Content-Length: %zu\r\n\r\n", &length) == 1) {
        std::string packet(length, '\0');
        if (std::fread(packet.data(), 1, length, stdin) != length) return;
        auto msg = codec.parse(packet);
        CHECK(msg);
        auto method = str(field(*msg, "method"));
        if (method == "textDocument/didOpen" && highlights == 4) {
            highlight(stale, 0);
            sendPacket(R"({"jsonrpc":"2.0","method":"$/progress","params":{"token":"backgroundIndexProgress","value":{"kind":"begin"}}})");
        } else if (method.starts_with("textDocument/semanticTokens/")) {
            const auto& params = field(*msg, "params");
            CHECK(!params.find("position"));
            if (get("ALPHA_TEST_SYNC") == "full") {
                CHECK(method == "textDocument/semanticTokens/range");
                CHECK(field(field(params, "range"), "start") == Value(position({})));
                CHECK(field(field(params, "range"), "end") == Value(position({0, 13})));
            } else {
                CHECK(method == "textDocument/semanticTokens/full" && !params.find("range"));
            }
            auto id = number(field(*msg, "id"));
            if (++highlights == 1) {
                highlight(id, 0);
                sendPacket(R"({"jsonrpc":"2.0","method":"workspace/semanticTokens/refresh","id":1000})");
            } else if (highlights == 2) {
                stale = id;
                sendPacket(R"({"jsonrpc":"2.0","method":"$/progress","params":{"token":"backgroundIndexProgress","value":{"kind":"begin"}}})");
            } else if (highlights == 3) {
                CHECK(changed && stale && highlights == 3);
                highlight(id, 1);
                highlight(stale, 0);
                sendPacket(R"({"jsonrpc":"2.0","method":"workspace/semanticTokens/refresh","id":1001})");
            } else {
                CHECK(highlights == 4);
                stale = id;
                sendPacket(R"({"jsonrpc":"2.0","method":"$/progress","params":{"token":"backgroundIndexProgress","value":{"kind":"end"}}})");
            }
        } else if (method == "textDocument/hover") {
            auto file = uri(fs::current_path() / "example.cpp");
            Object diagnostic{{"code", "test"}, {"message", "Missing include"},
                              {"range", Object{{"start", position({0, 2})}, {"end", position({0, 10})}}}};
            Object params{{"uri", file}, {"diagnostics", Array{diagnostic}}, {"version", 1}};
            sendPacket(*codec.serialize(Object{{"jsonrpc", "2.0"}, {"method", "textDocument/publishDiagnostics"},
                                               {"params", std::move(params)}}));
            parsed = true;
        } else if (method == "textDocument/completion") {
            CHECK(parsed);
            Array result{Object{{"label", "acceleration"}, {"detail", "float"}}};
            sendPacket(*codec.serialize(Object{{"jsonrpc", "2.0"}, {"id", field(*msg, "id")},
                                               {"result", std::move(result)}}));
        } else if (method == "textDocument/inlayHint" || method == "textDocument/codeAction" ||
                   method == "textDocument/formatting") {
            const auto& params = field(*msg, "params");
            CHECK(!params.find("position"));
            Object edit{{"range", Object{{"start", position({})}, {"end", position({})}}},
                        {"newText", "#include <movement>\n"}};
            Array result;
            if (method == "textDocument/inlayHint") {
                CHECK(field(field(params, "range"), "end") == Value(position({0, 13})));
                result.emplace_back(Object{{"position", position({0, 10})}, {"kind", 1}, {"label", ": float"}});
                sendPacket(R"({"jsonrpc":"2.0","method":"workspace/inlayHint/refresh","id":1002})");
            } else if (method == "textDocument/codeAction") {
                const auto& diagnostics = list(field(field(params, "context"), "diagnostics"));
                CHECK(parsed && diagnostics.size() == 1 && str(field(diagnostics.front(), "code")) == "test");
                CHECK(field(field(params, "range"), "start") == Value(position({0, 2})));
                Object changes{{uri(fs::current_path() / "example.cpp"), Array{edit}}};
                result.emplace_back(Object{{"title", "Add include"}, {"edit", Object{{"changes", changes}}}});
            } else {
                CHECK(number(field(field(params, "options"), "tabSize")) == 4);
                result.push_back(edit);
            }
            sendPacket(*codec.serialize(Object{{"jsonrpc", "2.0"}, {"id", field(*msg, "id")},
                                               {"result", std::move(result)}}));
        } else if (method == "textDocument/didChange") {
            auto& edits = list(field(field(*msg, "params"), "contentChanges"));
            CHECK(edits.size() == 1);
            if (get("ALPHA_TEST_SYNC") == "full") {
                CHECK(!edits[0].find("range") && str(field(edits[0], "text")) == "😀movement.ab");
            } else {
                CHECK(str(field(edits[0], "text")) == "b");
                auto& range = field(edits[0], "range");
                CHECK(field(range, "start") == Value(position({0, 12})));
                CHECK(field(range, "end") == Value(position({0, 13})));
            }
            changed = true;
        } else if (method == "textDocument/references") {
            CHECK(changed);
            auto name = uri(fs::current_path() / "example.cpp");
            Object row{{"uri", name}, {"range", Object{{"start", position({0, 0})}, {"end", position({0, 2})}}}};
            sendPacket(*codec.serialize(Object{{"jsonrpc", "2.0"}, {"id", field(*msg, "id")},
                                               {"result", Array(5000, row)}}));
        }
    }
}

int serve(std::string_view arg) {
#if defined(_WIN32)
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    auto config = get("MALLOC_CONF");
    bool optimized = get("LD_PRELOAD").ends_with("/libjemalloc.so.2") &&
                     config.find("background_thread:true") != std::string_view::npos;
    std::string_view answer;
    if (arg == "--probe")
        answer = optimized ? "optimized" : config.empty() ? "plain" : config;
    else {
        // Simulate a server incompatible with the allocator before the first handshake.
        if (optimized || get("ALPHA_TEST_SERVER_FAIL") == "1") return 1;
        answer = get("ALPHA_TEST_SYNC") == "full"
                     ? R"({"jsonrpc":"2.0","id":1,"result":{"capabilities":{"codeActionProvider":true,"documentFormattingProvider":true,"inlayHintProvider":true,"textDocumentSync":1,"semanticTokensProvider":{"range":true,"legend":{"tokenTypes":["class","variable"],"tokenModifiers":["readonly"]}}}}})"
                     : R"({"jsonrpc":"2.0","id":1,"result":{"capabilities":{"codeActionProvider":{},"documentFormattingProvider":{},"inlayHintProvider":{},"textDocumentSync":{"change":2},"semanticTokensProvider":{"full":{"delta":true},"legend":{"tokenTypes":["class","variable"],"tokenModifiers":["readonly"]}}}}})";
    }
    sendPacket(answer);
    serveRequests();
    return 0;
}
}

int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--builtin") {
        builtinChecks();
        return 0;
    }
    if (argc > 1) return serve(argv[1]);
    auto file = fs::absolute(argv[0]);
    auto root = file.parent_path();
#if defined(_WIN32)
    CHECK(!_wputenv_s(L"ALPHA_CLANGD", file.c_str()));
#else
    set("ALPHA_CLANGD", file.c_str());
#endif
    set("ALPHA_CLANGD_JEMALLOC", nullptr);
    set("ALPHA_TEST_SERVER_FAIL", nullptr);
    set("LD_PRELOAD", nullptr);
    set("MALLOC_CONF", nullptr);
    auto cpp = [&] { return lspServer(LspLanguage::Cpp, root); };
    for (const char* automatic : std::array<const char*, 4>{nullptr, "", "0", "auto"}) {
        set("ALPHA_CLANGD_JOBS", automatic);
        auto server = cpp();
        const auto jobs = std::ranges::find_if(server.arguments, [](auto& arg) { return arg.starts_with("-j="); });
        CHECK(jobs != server.arguments.end() && jobs->size() == 4 && jobs->back() >= '1' && jobs->back() <= '6');
        CHECK(server.name.contains(jobs->back()));
        if (!automatic) std::printf("Automatic clangd jobs: %c\n", jobs->back());
    }
    for (auto invalid : {"-1", "33", "3x", "99999999999999"}) {
        set("ALPHA_CLANGD_JOBS", invalid);
        CHECK(std::ranges::contains(cpp().arguments, std::string("-j=1")));
    }
    set("ALPHA_CLANGD_JOBS", "32");
    CHECK(std::ranges::contains(cpp().arguments, std::string("-j=32")));
    set("ALPHA_CLANGD_JOBS", "2");
    CHECK(std::ranges::contains(cpp().arguments, std::string("-j=2")));
    CHECK(cpp().launch == LspLaunch::PreferJemalloc);
    for (auto language : {LspLanguage::Slang, LspLanguage::Lua})
        CHECK(lspServer(language, root).launch == LspLaunch::Default);

    LspTransport process;
    auto probe = [&](LspLaunch policy) {
        CHECK(process.start(file, {"--probe"}, root, policy));
        std::string reply;
        waitFor([&] { return process.poll(reply); });
        process.stop();
        CHECK(process.optimized() == (reply == "optimized"));
        return reply;
    };
    const auto first = probe(cpp().launch);
    CHECK(first == "plain" || first == "optimized");
    CHECK(!std::getenv("LD_PRELOAD") && !std::getenv("MALLOC_CONF"));
    CHECK(probe(LspLaunch::Default) == "plain");
    set("MALLOC_CONF", "narenas:1");
    CHECK(probe(cpp().launch) == "narenas:1");
    set("MALLOC_CONF", nullptr);
#if !defined(_WIN32)
    set("LD_PRELOAD", "");
    CHECK(probe(cpp().launch) == "plain");
    set("LD_PRELOAD", nullptr);
#endif
    auto connect = [&](bool success) {
        LspClient client;
        client.start(LspLanguage::Cpp, root, root);
        waitFor([&] {
            client.poll();
            return client.ready() || client.failed();
        });
        CHECK(client.ready() == success);
        if (!success) return;
        client.sync(root / "example.cpp", "😀movement.ac", true);
        for (auto action : {LspAction::Format, LspAction::QuickFix, LspAction::Inlay})
            CHECK(client.supports(action));
        client.request(LspAction::QuickFix, {0, 4});
        client.request(LspAction::Completion, {0, 9});
        client.cancel(LspAction::Completion);
        client.request(LspAction::Completion, {0, 11}, "ac");
        // Other requests must go through before the first diagnostics unblock completion.
        client.request(LspAction::Hover, {0, 1});
        waitFor([&] {
            auto reply = client.poll();
            CHECK(!client.failed());
            if (!reply) return false;
            CHECK(reply->action == LspAction::Completion && reply->choices.size() == 1);
            CHECK(reply->choices[0].text == "acceleration" && reply->choices[0].detail == "float");
            return true;
        });
        auto awaitReply = [&](LspAction action) {
            std::optional<LspClient::Reply> result;
            waitFor([&] {
                result = client.poll();
                CHECK(!client.failed());
                return bool(result);
            });
            CHECK(result->action == action && result->error.empty());
            return std::move(*result);
        };
        auto fixes = awaitReply(LspAction::QuickFix).fixes;
        CHECK(fixes.size() == 1 && fixes.front().edits.size() == 1 && fixes.front().title == "Add include");
        client.request(LspAction::Format, {});
        auto edits = awaitReply(LspAction::Format).edits;
        CHECK(edits.size() == 1 && edits.front().path == root / "example.cpp");
        client.request(LspAction::Inlay, {}, {}, {0, 13});
        auto hints = awaitReply(LspAction::Inlay).hints;
        CHECK(hints.size() == 1 && hints.front().label == ": float");
        CHECK(client.takeHintRefresh() && !client.takeHintRefresh());
        waitFor([&] {
            CHECK(!client.poll() && !client.failed());
            client.highlight("😀movement.ac");
            return client.indexing();
        });
        auto tokens = client.takeSemantics();
        CHECK(tokens && tokens->size() == 1);
        CHECK(tokens->front() == SemanticToken{4, 12, SemanticKind::Type, true});
        client.sync(root / "example.cpp", "😀movement.ab", true);
        CHECK(!client.takeSemantics());
        waitFor([&] {
            CHECK(!client.poll() && !client.failed());
            client.highlight("😀movement.ab");
            tokens = client.takeSemantics();
            return tokens.has_value();
        });
        client.request(LspAction::References, {0, 2});
        waitFor([&] {
            auto reply = client.poll();
            CHECK(!client.failed());
            if (!reply) return false;
            CHECK(reply->action == LspAction::References && reply->targets.size() == 5000);
            CHECK(reply->targets.back().range.end == LspPosition{0, 2});
            return true;
        });
        CHECK(tokens->size() == 1);
        CHECK(tokens->front() == SemanticToken{4, 12, SemanticKind::Variable, true});
        waitFor([&] {
            CHECK(!client.poll() && !client.failed());
            client.highlight("😀movement.ab");
            return !client.indexing();
        });
        client.sync(root / "other.cpp", "😀movement.ab", true);
        waitFor([&] {
            CHECK(!client.poll() && !client.failed());
            return client.indexing();
        });
        CHECK(!client.takeSemantics());
        client.invalidate();
        CHECK(!client.takeSemantics());
    };
    set("ALPHA_TEST_SYNC", "incremental");
    connect(true);
    set("ALPHA_TEST_SYNC", "full");
    connect(true);
    set("ALPHA_TEST_SERVER_FAIL", "1");
    connect(false);
    set("ALPHA_CLANGD_JEMALLOC", "0");
    CHECK(cpp().launch == LspLaunch::Default);
    CHECK(probe(cpp().launch) == "plain");
    std::printf("clangd launch policy: %s\n", first.c_str());
}
