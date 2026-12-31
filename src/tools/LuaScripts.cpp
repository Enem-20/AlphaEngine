#include "Hints.hpp"
#include <Alpha/Engine/Authoring/LuaTokens.hpp>
#include <Alpha/Contracts/IO.hpp>

namespace Hints {
namespace {
namespace Lua = Alpha::Engine::Authoring::LuaSource;
struct Token { View text; String docs; };

std::vector<Token> tokenize(View source) {
    std::vector<Token> tokens;
    Lua::Tokens scan{source};
    scan.take("\xef\xbb\xbf");
    for (;;) {
        String docs;
        if (!scan.skip(&docs) || scan.input.empty()) break;
        auto start = scan.input;
        if ("[\"'"sv.contains(start.front())) {
            if (!scan.literal()) break;
        } else if (scan.word().empty() && !scan.take("...") && !scan.take("==")) scan.input.remove_prefix(1);
        tokens.push_back({start.substr(0, start.size() - scan.input.size()), std::move(docs)});
    }
    tokens.resize(tokens.size() + 5);
    return tokens;
}

String signature(const Token* arg, const String& docs) {
    std::map<String, String> types;
    List returns, args;
    for (auto& line : split(docs, '\n')) {
        Alpha::IO::Reader input(line);
        String key, name, type;
        if (!(input >> key >> name)) continue;
        if (key == "param" && input >> type) types[name] = type;
        if (key == "return") returns.push_back(name);
    }
    for (; arg->text != ")"; ++arg) {
        if (arg->text == ",") continue;
        if (!word(arg->text) && arg->text != "...") return "function";
        String key(arg->text);
        args.push_back(key + ": " + (types.contains(key) ? types[key] : "any"));
    }
    return "fun(" + join(args) + "): " + (returns.empty() ? "any" : join(returns));
}

String publicFields(View source) {
    auto tokens = tokenize(source);
    Names hidden{"_G", "self"};
    std::map<String, String> fields;
    int depth{};
    bool hook{};
    for (auto t = tokens.data(); !t->text.empty(); ++t) {
        auto key = t->text;
        if (!depth) {
            if (key == "local") {
                auto p = t + 1 + (t[1].text == "function");
                for (; word(p->text); p += 2) {
                    hidden.emplace(p->text);
                    if (p[1].text != ",") break;
                }
            }
            String name, type;
            if (key == "function" && t[2].text == "(") {
                name = t[1].text;
                type = signature(t + 3, t->docs);
            } else if (word(key) && t[1].text == "=" && (t == tokens.data() ||
                       (t[-1].text != "." && t[-1].text != ":" && t[-1].text != ","))) {
                name = key;
                auto value = t[2].text;
                if (value == "function" && t[3].text == "(") type = signature(t + 4, t->docs);
                else if (auto pos = t->docs.find("type "); pos != String::npos)
                    Alpha::IO::Reader(t->docs.substr(pos + 5)) >> type;
                else if (value == "true" || value == "false") type = "boolean";
                else if (value == "{") type = "table";
                else if (!value.empty() && "'\"["sv.contains(value.front())) type = "string";
                else if (!value.empty() && std::isdigit(static_cast<unsigned char>(value.front()))) type = "number";
                else type = "any";
            }
            if (word(name) && !hidden.contains(name)) {
                if (Lua::lifecycle(name)) hook = true;
                else fields[name] = type;
            }
        }
        if (key == "function" || key == "if" || key == "do" || key == "repeat" || key == "(" || key == "[" || key == "{") ++depth;
        if (key == "end" || key == "until" || key == ")" || key == "]" || key == "}") --depth;
    }
    if (!hook && fields.empty()) return {};
    String out;
    for (auto& [key, type] : fields) out += "---@field " + field(key) + " " + type + "\n";
    return out + "local object = {}\n";
}
}

String luaScripts(const List& roots, const Names& reserved, Aliases& aliases) {
    std::map<String, fs::path> files;
    std::map<String, int> counts;
    for (auto& root : roots) {
        std::error_code ec;
        for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
            const auto& file = it->path();
            if (file.extension() == ".lua" && !it->is_symlink(ec) && it->is_regular_file(ec))
                files[file.lexically_relative(root).generic_string()] = file;
        }
    }
    for (auto& [key, file] : files) ++counts[file.stem().string()];
    String out;
    unsigned index{};
    for (auto& [key, file] : files) {
        auto name = file.stem().string();
        bool unique = counts[name] == 1;
        auto owner = "Alpha.Scripts." + (unique && word(name) ? name : "File.Item" + std::to_string(index));
        ++index;
        auto data = publicFields(read(file));
        if (data.empty()) continue;
        if (unique && !reserved.contains(name)) aliases[owner].push_back(name);
        if (!reserved.contains(key)) aliases[owner].push_back(key);
        if (aliases.contains(owner)) out += "do\n---@class " + owner + "\n" + data + "end\n\n";
    }
    return out;
}
}
