#include <Alpha/Engine/Authoring/LuaTokens.hpp>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>
#include <unordered_set>

namespace {
using namespace std::literals;
namespace fs = std::filesystem;
using namespace Alpha::Engine::Authoring::LuaSource;

struct Declaration {
    Tokens tokens;
    std::string hints;

    bool field(std::string_view key, std::string& out) {
        if (!tokens.skip() || !tokens.take("=") || !tokens.skip() || tokens.input.empty()) return false;
        if (tokens.input.front() == '"' || tokens.input.front() == '\'') {
            hints += "string\n";
            const char quote = tokens.input.front();
            tokens.input.remove_prefix(1);
            out += "    std::string " + std::string(key) + " = \"";
            while (!tokens.input.empty()) {
                char c = tokens.input.front();
                tokens.input.remove_prefix(1);
                if (c == quote) {
                    out += "\";\n";
                    return true;
                }
                if (c == '\n' || c == '\r') return false;
                if (c == '\\') {
                    if (tokens.input.empty() || !"\\\"'ntr"sv.contains(tokens.input.front())) return false;
                    out += '\\';
                    c = tokens.input.front();
                    tokens.input.remove_prefix(1);
                } else if (c == '"') out += '\\';
                out += c;
            }
            return false;
        }
        for (auto literal : {"true"sv, "false"sv}) if (tokens.take(literal)) {
            hints += "boolean\n";
            out += "    bool " + std::string(key) + " = " + std::string(literal) + ";\n";
            return true;
        }
        double value{};
        auto [end, error] = std::from_chars(tokens.input.data(), tokens.input.data() + tokens.input.size(), value);
        if (error != std::errc{} || !std::isfinite(value)) return false;
        tokens.input.remove_prefix(end - tokens.input.data());
        char number[64];
        auto result = std::to_chars(number, number + sizeof number, value, std::chars_format::scientific);
        if (result.ec != std::errc{}) return false;
        hints += "number\n";
        out += "    double " + std::string(key) + " = " + std::string(number, result.ptr) + ";\n";
        return true;
    }

    bool methods(std::string_view table) {
        while (tokens.skip() && !tokens.input.empty()) {
            if ("[\"'"sv.contains(tokens.input.front())) {
                if (!tokens.literal()) return false;
                continue;
            }
            const auto token = tokens.word();
            if (token.empty()) {
                tokens.input.remove_prefix(1);
                continue;
            }
            if (token == "return") {
                Tokens tail{tokens.input};
                if (tail.word() == table && tail.skip()) {
                    tail.take(";");
                    if (tail.skip() && tail.input.empty()) return true;
                }
            }
            if (token != "function" || tokens.word() != table || !tokens.skip() || !tokens.take(":")) continue;
            const auto name = tokens.word();
            if (name.empty() || !tokens.skip() || !tokens.take("(")) return false;
            std::string args;
            while (tokens.skip() && !tokens.take(")")) {
                auto arg = tokens.word();
                if (arg.empty()) {
                    if (!tokens.take("...")) return false;
                    arg = "...";
                }
                if (!args.empty()) args += ", ";
                args += arg;
                if (!tokens.skip() || (!tokens.input.starts_with(')') && !tokens.take(","))) return false;
            }
            if (!lifecycle(name)) hints += "function object:" + std::string(name) + "(" + args + ") end\n";
        }
        return false;
    }

    bool parse(std::string_view name, std::string& out) {
        tokens.take("\xef\xbb\xbf");
        const auto first = tokens.word();
        std::string_view table;
        if (first == "local") {
            table = tokens.word();
            if (table.empty() || !tokens.skip() || !tokens.take("=")) return false;
        } else if (first != "return") return false;
        if (!tokens.skip() || !tokens.take("{")) return false;
        std::unordered_set<std::string_view> keys;
        while (tokens.skip() && !tokens.input.starts_with('}')) {
            const auto key = tokens.word();
            hints += "---@field " + std::string(key) + " ";
            if (key.empty() || key == name || lifecycle(key) || !keys.insert(key).second ||
                !field(key, out) || !tokens.skip()) return false;
            if (!tokens.take(",") && !tokens.take(";")) break;
        }
        if (!tokens.take("}") || !tokens.skip()) return false;
        hints += "local object = {}\n";
        if (!table.empty()) return methods(table);
        tokens.take(";");
        return tokens.skip() && tokens.input.empty();
    }
};

bool write(const fs::path& path, const std::string& text) {
    std::ifstream old(path, std::ios::binary);
    if (old && std::string(std::istreambuf_iterator<char>{old}, {}) == text) return true;
    old.close();
    std::ofstream output(path, std::ios::binary);
    output << text;
    output.close();
    if (!output) std::cerr << "Cannot write " << path << '\n';
    return bool(output);
}
}

int components(int argc, char** argv) {
    if (argc != 4) return 1;
    const fs::path file(argv[1]);
    const auto name = file.stem().string();
    std::ifstream stream(file, std::ios::binary);
    std::string source(std::istreambuf_iterator<char>{stream}, {});
    Declaration parser{{source}, {}};
    std::string header = "#pragma once\n#include <Alpha/Engine/GameObject.hpp>\n\n"
        "struct [[=Alpha::Engine::LuaComponent{}]] " + name + " {\n";
    if (!stream || name.empty() || !letters.contains(name.front()) || name == "Transform" ||
        name.find_first_not_of(identifiers) != name.npos || source.contains('\0') || !parser.parse(name, header)) {
        const auto line = 1 + std::ranges::count(std::string_view(source).substr(0, source.size() - parser.tokens.input.size()), '\n');
        std::cerr << file.string() << ':' << line << ": invalid Lua component declaration, expected unique named number, boolean or string fields\n";
        return 1;
    }
    header += "};\n";
    return write(argv[2], header) && write(argv[3], parser.hints) ? 0 : 1;
}
