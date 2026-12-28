#pragma once

#include "DebuggerMI.hpp"
#include "NativeDebugger.hpp"

namespace Editor {
inline Alpha::Engine::Status checkNativeDebugger() {
    namespace mi = DebuggerMI;
    using Alpha::Engine::fail;
    constexpr std::string_view stack = R"mi(^done,stack=[frame={level="0",args=[{name="line",value="9"}],line="17",fullname="game dir/a,b.cpp"},frame={level="1",line="4"}])mi";
    int frames{};
    bool valid = true;
    mi::fields(mi::find(stack, "stack"), [&](auto name, auto item) {
        valid &= name == "frame" && mi::number(item, "level") == frames &&
                 mi::number(item, "line") == (frames ? 4 : 17);
        if (!frames) valid &= mi::text(item, "fullname") == "game dir/a,b.cpp";
        ++frames;
        return true;
    });
    if (!valid || frames != 2) return fail("Invalid GDB stack or nested argument parsing");
    constexpr std::string_view value = R"mi({name="s",value="\"{x,y}\\foo\040bar\""})mi";
    if (mi::text(value, "value") != "\"{x,y}\\foo bar\"" || mi::number(value, "missing") != 0)
        return fail("GDB escaped local values were lost");
    constexpr std::string_view path = R"(C:\Game Folder\"file".cpp)";
    if (mi::decode(mi::quote(path)) != path) return fail("GDB breakpoint path quoting failed");
    NativeDebugger debugger;
    if (debugger.start("game", ".") || debugger.breakpoints({}) || debugger.active() || debugger.paused())
        return fail("GDB accepted a relative binary or an inactive command");
    return {};
}
}
