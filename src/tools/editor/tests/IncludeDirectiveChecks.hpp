#pragma once

#include "IncludeDirective.hpp"
#include <Alpha/Contracts/Result.hpp>

namespace Editor {
inline Alpha::Engine::Status checkIncludeDirective() {
    using Alpha::Engine::fail;
    const auto matches = [](std::string_view line, std::string_view path, bool angled) {
        const auto directive = IncludeDirective::parse(line);
        return directive && directive->path == path && directive->angled == angled &&
               directive->begin == line.find(path) && directive->end == directive->begin + path.size() &&
               directive->path.data() == line.data() + directive->begin;
    };
    static_assert(matches(" \t/* пролог */ # /* a */ include\t\"../путь/my header.hpp\" // tail\r\n",
                 "../путь/my header.hpp", false) &&
        matches("#include<Alpha/Engine/Game.hpp> /* end */", "Alpha/Engine/Game.hpp", true) &&
        matches("\xef\xbb\xbf#\tinclude/**/\"dir\\file.h\"", "dir\\file.h", false));
    for (const auto line : {"", "#include", "#include HEADER", "#include_next <a>", "#included <b>",
                            "#include \"\"", "#include <>", "#include \"broken", "#include <broken",
                            "#include \"a\" extra", "x #include <a>", "// #include <a>", "/* #include <b> */",
                            "/* #include <b>", "\"#include <a>\"", "#include <a\nb>"})
        if (IncludeDirective::parse(line)) return fail("Unexpected include directive");
    return {};
}
}
