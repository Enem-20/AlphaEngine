#pragma once

#include <cctype>
#include <string>
#include <string_view>

namespace Editor {
class CodeMethods {
    using View = std::string_view;
    static bool word(char c) { return c == '_' || std::isalnum(static_cast<unsigned char>(c)); }
    static View trim(View text) {
        auto first = text.find_first_not_of(" \t\n\r");
        if (first == View::npos) return {};
        return text.substr(first, text.find_last_not_of(" \t\n\r") + 1 - first);
    }
    static View last(View text) {
        auto start = text.size();
        while (start && word(text[start - 1])) --start;
        return text.substr(start);
    }
    static bool sceneApplication(View type) {
        if (!type.ends_with('>')) return false;
        unsigned depth{};
        for (auto i = type.size(); i--;) {
            if (type[i] == ';') break;
            if (type[i] == '>') ++depth;
            if (type[i] == '<' && !--depth) {
                auto name = last(trim(type.substr(0, i)));
                return name == "RegisteredApplication" || name == "SceneApplication";
            }
        }
        return false;
    }
    static View typeOf(View name, View source) {
        for (auto end = source.size(); end;) {
            auto pos = source.rfind(name, end - 1);
            if (pos == View::npos) break;
            end = pos;
            if (!pos || (pos + name.size() < source.size() && word(source[pos + name.size()]))) continue;
            auto prefix = source.substr(0, pos);
            auto split = prefix.find_last_not_of(" \t\r\n&*");
            if (split == View::npos || split + 1 == pos) continue;
            auto declaration = prefix.substr(0, split + 1);
            if (sceneApplication(declaration)) return "Game::Application";
            auto type = last(declaration);
            if (type.empty() || type == "return" || type == "co_return" || type == "else") continue;
            if (type == "auto") {
                if (last(trim(declaration.substr(0, declaration.size() - 4))) == "Application")
                    return "Game::Application";
                auto init = trim(source.substr(pos + name.size()));
                if (!init.starts_with('=')) return {};
                init = trim(init.substr(1));
                auto value = trim(init.substr(0, init.find_first_of("({;")));
                if (sceneApplication(value)) return "Game::Application";
                if (value.ends_with(".get")) {
                    auto storage = value.substr(0, value.size() - 4);
                    auto at = prefix.rfind(storage);
                    if (at == View::npos || storage.empty()) return {};
                    auto kind = trim(prefix.substr(0, at));
                    auto open = kind.rfind('<');
                    if (open == View::npos || !kind.ends_with('>') || last(kind.substr(0, open)) != "SessionStorage")
                        return {};
                    return trim(kind.substr(open + 1, kind.size() - open - 2));
                }
                return last(value);
            }
            return type;
        }
        return {};
    }
    static bool application(View type, View source) {
        if (type == "Game::Application") return true;
        for (auto end = source.size(); end;) {
            auto at = source.rfind(type, end - 1);
            if (at == View::npos) break;
            end = at;
            if ((at && word(source[at - 1])) || (at + type.size() < source.size() && word(source[at + type.size()])))
                continue;
            auto before = trim(source.substr(0, at));
            if (last(before) == "Application" || before.ends_with("concept Application = requires(")) return true;
            if (last(before) == "class" || last(before) == "typename") return false;
            if (last(before) != "using") continue;
            auto definition = source.substr(at + type.size());
            definition = definition.substr(0, definition.find(';'));
            return sceneApplication(trim(definition));
        }
        return false;
    }
    // Keep declarations in open scopes. Completed functions, including their
    // template parameters, cannot supply the type of a later receiver.
    static std::string visible(View code) {
        std::string result(code);
        unsigned depth{};
        auto end = code.size();
        for (auto i = end; i--;) {
            if (code[i] == '}') {
                if (!depth) end = i + 1;
                ++depth;
            } else if (depth && code[i] == '{' && !--depth) {
                auto first = code.find_last_of("{};", i);
                first = first == View::npos ? 0 : first + 1;
                auto head = trim(code.substr(first, i - first));
                // Preserve variables with braced initializers.
                if (head.contains(')') || head.starts_with("template") ||
                    head.starts_with("class ") || head.starts_with("struct ")) i = first;
                std::fill(result.begin() + i, result.begin() + end, ' ');
            }
        }
        return result;
    }
    static void members(View body, bool visible, auto&& add) {
        unsigned depth{};
        while (!body.empty()) {
            auto stop = body.find_first_of("{};");
            if (stop == View::npos) break;
            auto part = trim(body.substr(0, stop));
            auto delimiter = body[stop];
            body.remove_prefix(stop + 1);
            if (delimiter == '}') {
                if (!depth) return;
                --depth;
                continue;
            }
            if (depth) {
                if (delimiter == '{') ++depth;
                continue;
            }
            if (delimiter == '{') ++depth;
            for (auto access : {View("private:"), View("protected:"), View("public:")})
                if (part.starts_with(access)) {
                    visible = access == "public:";
                    part = trim(part.substr(access.size()));
                    break;
                }
            if (!visible) continue;
            auto open = part.find('('), close = part.rfind(')');
            if (open == View::npos || close == View::npos || close < open) continue;
            auto head = trim(part.substr(0, open));
            auto name = last(head);
            if (name.empty() || name == head || head.contains('=') || head.contains('/')) continue;
            auto result = trim(head.substr(0, head.size() - name.size()));
            add(name, part.substr(open, close - open + 1), result);
        }
    }

  public:
    static void luaSignature(View name, View args, auto&& add) {
        add(name, args);
        auto split = name.find_last_of(".:");
        if (split == View::npos) return;
        std::string alternate(name);
        if (name[split] == ':') {
            alternate[split] = '.';
            add(alternate, args.empty() ? std::string("self") : "self, " + std::string(args));
        } else if (trim(args.substr(0, args.find(','))) == "self") {
            alternate[split] = ':';
            add(alternate, args.contains(',') ? trim(args.substr(args.find(',') + 1)) : View{});
        }
    }
    static void lua(View source, auto&& add) {
        while (!source.empty()) {
            auto stop = source.find('\n');
            auto line = trim(source.substr(0, stop));
            source = stop == View::npos ? View{} : source.substr(stop + 1);
            if (line.starts_with("local ")) line = trim(line.substr(6));
            auto open = line.find('('), close = line.find(')');
            if (open == View::npos || close == View::npos || close < open) continue;
            auto name = trim(line.substr(0, open));
            if (name.starts_with("function ")) name = trim(name.substr(9));
            else if (auto eq = name.find('='); eq != View::npos && trim(name.substr(eq + 1)) == "function")
                name = trim(name.substr(0, eq));
            else continue;
            if (name.empty() || name.find_first_not_of(
                    "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.:") != View::npos) continue;
            add(name, trim(line.substr(open + 1, close - open - 1)));
        }
    }
    static View cpp(View key, View source, auto&& add) {
        auto context = visible(source);
        auto type = typeOf(key.substr(0, key.size() - 1), context);
        if (type.empty()) return {};
        if (type == "Runtime") return "runtime.";
        if (application(type, context)) {
            add("start", "(Runtime& runtime)", "Status");
            add("frame", "(Runtime& runtime, float dt)", "Status");
            return key;
        }
        for (auto kind : {View("struct "), View("class ")}) {
            auto start = source.rfind(std::string(kind) + std::string(type));
            if (start == View::npos) continue;
            auto body = trim(source.substr(start + kind.size() + type.size()));
            if (!body.starts_with('{')) continue;
            members(body.substr(1), kind == "struct ", add);
            return key;
        }
        return {};
    }
};
}
