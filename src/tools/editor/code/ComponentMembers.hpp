#pragma once
#include <cctype>
#include <span>
#include <string_view>

namespace Editor {

// Only data members of a recognized component are exported to other languages.
// Ignore methods, nested types and declarations that need a C++ type checker.
struct ComponentMembers {
    using View = std::string_view;
    static void each(std::span<const View> body, auto&& declare) {
        bool skip{}, initializer{}, hasType{};
        int braces{}, brackets{}, parens{}, angles{};
        View name;
        auto reset = [&] {
            skip = initializer = hasType = false;
            name = {};
            angles = 0;
        };
        for (auto part : body) {
            if (part == "{") {
                ++braces;
                continue;
            }
            if (part == "}") {
                if (!braces) return;
                if (!--braces && skip) reset();
                continue;
            }
            if (braces) continue;
            if (part == "(") {
                if (!initializer) skip = true;
                ++parens;
            } else if (part == ")" && parens) --parens;
            if (parens) continue;
            if (part == "[") ++brackets;
            else if (part == "]" && brackets) --brackets;
            if (brackets) continue;
            if (part == ";" || (part == "," && !angles)) {
                if (hasType && !skip && !name.empty()) declare(name);
                if (part == ";") reset();
                else { name = {}; initializer = false; }
                continue;
            }
            if (initializer || skip) continue;
            if (part == "<") ++angles;
            else if (part == ">" && angles) --angles;
            if (angles) continue;
            if (part == ":") reset();
            else if (part == "=") initializer = true;
            else if (part == "static" || part == "using" || part == "typedef" || part == "enum" ||
                     part == "struct" || part == "class" || part == "friend") skip = true;
            else if (part.front() == '_' || std::isalpha(static_cast<unsigned char>(part.front()))) {
                if (!name.empty()) hasType = true;
                name = part;
            }
        }
    }
};
}
