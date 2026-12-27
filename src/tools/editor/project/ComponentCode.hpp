#pragma once

#include <Alpha/Engine/SaveFile.hpp>
#include <algorithm>
#include <cctype>

namespace Editor {
class ComponentCode {
    using Path = std::filesystem::path;
    using View = std::string_view;

    static bool word(char c) {
        return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || static_cast<unsigned char>(c) >= 128;
    }
    static View trim(View s) {
        const auto last = s.find_last_not_of(" \t\r\n");
        return last == View::npos ? View{} : s.substr(0, last + 1);
    }
    static bool endsWord(View prefix, View name) {
        return prefix.ends_with(name) && (prefix.size() == name.size() || !word(prefix[prefix.size()-name.size()-1]));
    }
    static bool qualified(View before) {
        return before.ends_with("::") && endsWord(trim(before.substr(0, before.size()-2)), "Components");
    }
    static std::size_t after(View text, View end, std::size_t start) {
        const auto pos = text.find(end, start);
        return pos == View::npos ? text.size() : pos + end.size();
    }
    static bool componentString(View before, bool lua) {
        before = trim(before);
        if (before.ends_with('(')) {
            const auto call = trim(before.substr(0, before.size()-1));
            return call.ends_with("Component") || endsWord(call, "component") || endsWord(call, "componentType") ||
                   call.ends_with("components.find") || call.ends_with("components_.find");
        }
        if (before.ends_with("==") || before.ends_with("!=") || before.ends_with("~=") || before.ends_with('=')) {
            before.remove_suffix(before.ends_with("==") || before.ends_with("!=") || before.ends_with("~=") ? 2 : 1);
            const auto key = trim(before);
            return endsWord(key, "type") || endsWord(key, "component") || endsWord(key, "componentType");
        }
        if (lua) return false;
        const auto start = before.find_last_of(';');
        auto prefix = before.substr(start == View::npos ? 0 : start+1);
        if (before.ends_with('?') || before.ends_with(':')) return prefix.contains(".type");
        if (before.ends_with('{')) return prefix.contains("Component") || prefix.contains("components");
        if (before.ends_with('<')) return true;
        if (!before.ends_with(',')) return false;
        auto angle = prefix.rfind('<');
        return angle != View::npos && !prefix.substr(angle).contains('>');
    }
    static std::size_t quotedEnd(View s, std::size_t i) {
        const char quote = s[i++];
        while (i < s.size()) {
            if (s[i] == quote) return i+1;
            if (s[i] == '\\' && i+1 < s.size()) ++i;
            ++i;
        }
        return i;
    }

  public:
    static bool identifier(View name) {
        constexpr View reserved =
            " alignas alignof and and_eq asm auto bitand bitor bool break case catch char char8_t char16_t char32_t "
            "class compl concept const consteval constexpr constinit const_cast continue co_await co_return co_yield "
            "decltype default delete do double dynamic_cast else enum explicit export extern false float for friend "
            "goto if inline int long mutable namespace new noexcept not not_eq nullptr operator or or_eq private "
            "protected public register reinterpret_cast requires return short signed sizeof static static_assert "
            "static_cast struct switch template this thread_local throw true try typedef typeid typename union "
            "unsigned using virtual void volatile wchar_t while xor xor_eq defaults ";
        return !name.empty() && std::isalpha(static_cast<unsigned char>(name.front())) &&
               std::ranges::all_of(name, [](unsigned char c) { return c < 128 && word(c); }) &&
               !reserved.contains(" " + std::string(name) + " ");
    }
    static Alpha::Engine::Status rewrite(const Path& path, std::string& bytes,
                                         const std::string& from, const std::string& to, bool own) {
        using Alpha::Engine::fail;
        const bool lua = path.extension() == ".lua";
        const bool cmake = path.filename() == "CMakeLists.txt" || path.extension() == ".cmake";
        const View s(bytes);
        const std::string header = from + ".hpp", source = from + ".cpp";
        const bool imports = own || s.contains("namespace Gameplay::Components") ||
                             s.contains("using namespace Components") || s.contains("using Components::" + from) ||
                             s.contains("using Gameplay::Components::" + from);
        std::string result;
        std::size_t last{};
        auto replace = [&](std::size_t start, std::size_t end, View value) {
            result += s.substr(last, start - last);
            result += value;
            last = end;
        };
        auto used = [&](std::size_t at) {
            return fail(":" + std::to_string(1 + std::ranges::count(s.substr(0, at), '\n')) +
                        " still uses " + from + ". Remove the code reference first");
        };
        for (std::size_t i = 0; i < s.size();) {
            const auto rest = s.substr(i);
            bool comment = lua && rest.starts_with("--");
            if (lua && (comment || s[i] == '[')) {
                const auto start = i + (comment ? 2 : 0);
                if (start < s.size() && s[start] == '[') {
                    auto stop = s.find_first_not_of('=', start+1);
                    if (stop < s.size() && s[stop] == '[') {
                        i = after(s, "]" + std::string(stop-start-1, '=') + "]", stop+1);
                        continue;
                    }
                }
            }
            if (comment || (!lua && rest.starts_with("//")) || (cmake && s[i] == '#')) {
                i = after(s, "\n", i);
                continue;
            }
            if (!lua && rest.starts_with("/*")) {
                i = after(s, "*/", i+2);
                continue;
            }
            if (!lua && rest.starts_with("R\"")) {
                auto open = rest.find('(');
                if (open != View::npos && open <= 18) {
                    i = after(s, ")" + std::string(rest.substr(2, open-2)) + "\"", i+open+1);
                    continue;
                }
            }
            if (s[i] == '"' || s[i] == '\'' || s[i] == '<') {
                auto before = trim(s.substr(0,i));
                const bool include = !lua && !cmake && endsWord(before, "include");
                if (s[i] == '<' && !include) { ++i; continue; }
                if (!lua && s[i] == '\'' && i && std::isdigit(static_cast<unsigned char>(s[i-1]))) { ++i; continue; }
                auto end = s[i] == '<' ? after(s, ">", i+1) : quotedEnd(s,i);
                if (end < i+2) break;
                auto text = s.substr(i+1, end-i-2);
                const auto slash = text.rfind('/');
                const auto leaf = text.substr(slash == View::npos ? 0 : slash+1);
                if ((leaf == header || leaf == source) &&
                    (slash == View::npos || endsWord(text.substr(0, slash), "components"))) {
                    if (include && to.empty()) {
                        auto line = s.rfind('\n', i);
                        line = line == View::npos ? 0 : line+1;
                        replace(line, after(s, "\n", end), {});
                        i = last;
                        continue;
                    }
                    if (include || text.contains("components/") || own) {
                        if (to.empty()) return used(i);
                        replace(end-5-from.size(), end-5, to);
                    }
                } else if (text == "C:" + from || (text == from && componentString(before, lua))) {
                    if (to.empty()) return used(i);
                    replace(end-1-from.size(), end-1, to);
                }
                i = end;
                continue;
            }
            if (!word(s[i])) { ++i; continue; }
            const auto start = i++;
            while (i < s.size() && word(s[i])) ++i;
            if (lua || s.substr(start,i-start) != from) continue;
            auto prefix = trim(s.substr(0,start));
            if (cmake) {
                if (!prefix.ends_with("components/") || !(s.substr(i).starts_with(".cpp") || s.substr(i).starts_with(".hpp")))
                    continue;
            } else if (!qualified(prefix)) {
                const bool forward = (endsWord(prefix, "struct") || endsWord(prefix, "class")) &&
                                     prefix.contains("namespace Components");
                if (!forward && (!imports || prefix.ends_with("::") || prefix.ends_with('.') || prefix.ends_with("->")))
                    continue;
            }
            if (to.empty()) return used(start);
            replace(start,i,to);
        }
        if (last) {
            result += s.substr(last);
            bytes = std::move(result);
        }
        return {};
    }
};
}
