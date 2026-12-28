#pragma once

#include "DebuggerMI.hpp"
#include "NativeBreakpoints.hpp"
#include "NativeDebugger.hpp"

namespace Editor {
inline Alpha::Engine::Status checkNativeBreakpoints() {
    using Alpha::Engine::fail;
    NativeBreakpoints points;
    const DebugBreakpoint pair[]{{"run.cpp", 7}, {"run.cpp", 9}};
    const std::span first(pair, 1);
    std::vector<std::pair<DebugBreakpoint, int>> commands;
    auto queue = [&](const auto& point, int number) { commands.emplace_back(point, number); };
    points.update(first, queue);
    points.update(pair, queue);
    points.update(pair, queue);
    if (commands.size() != 2 || commands[0].first != pair[0] || commands[1].first != pair[1] ||
        commands[0].second || commands[1].second)
        return fail("Duplicate GDB insertion while waiting for a reply");
    if (!points.complete(pair[0], R"(^done,bkpt={number="18",line="7"})", queue))
        return fail("Missing native breakpoint id");
    points.update(first, queue);
    if (!points.complete(pair[1], R"(^done,bkpt={number="23",line="9"})", queue) ||
        commands.size() != 3 || commands.back().first != pair[1] || commands.back().second != 23)
        return fail("Late insertion removed an unrelated breakpoint");
    points.update(pair, queue);
    if (!points.complete(pair[1], "^done", queue) || commands.size() != 4 ||
        commands.back().first != pair[1] || commands.back().second)
        return fail("Re-adding a breakpoint during removal lost the marker");
    if (!points.complete(pair[1], "^error", queue)) return fail("Unexpected breakpoint error");
    points.update({}, queue);
    if (commands.size() != 5 || commands.back().first != pair[0] || commands.back().second != 18)
        return fail("Failed insertion lost an existing GDB breakpoint");
    return {};
}

inline Alpha::Engine::Status checkNativeDebugger() {
    if (auto result = checkNativeBreakpoints(); !result) return result;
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
