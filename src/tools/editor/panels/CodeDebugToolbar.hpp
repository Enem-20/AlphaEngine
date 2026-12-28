#pragma once

#include "DebugSession.hpp"
#include "DropdownButton.hpp"
#include <array>

namespace Editor {
class CodeDebugToolbar {
    struct Command {
        std::string_view label;
        std::string_view compact;
        void (DebugSession::*invoke)();
    };
    static constexpr Command running[]{
        {"Pause", "Pause", &DebugSession::pause}, {"Stop", "Stop", &DebugSession::requestStop},
        {"Pause Lua", "Lua", &DebugSession::pauseLua}
    };
    static constexpr Command paused[]{
        {"Continue", "Run", &DebugSession::resume}, {"Stop", "Stop", &DebugSession::requestStop},
        {"Step over", "Over", &DebugSession::stepOver}, {"Step into", "Into", &DebugSession::stepIn},
        {"Step out", "Out", &DebugSession::stepOut}
    };
    DropdownButton destination_, backend_, combined_, actions_;
    std::array<std::string_view, std::size(paused)> labels_{};
    std::span<const Command> commands_;

    int controls(Surface& ui, Box bar, DebugSession& session) {
        const auto commands = session.paused() ? std::span<const Command>(paused) : std::span<const Command>(running);
        if (commands_.data() != commands.data()) actions_.close();
        commands_ = commands;
        const int count = int(commands.size());
        const int width = std::min(84, (bar.w + 3) / count);
        if (width < 54) {
            for (int i = 0; i < count; ++i) labels_[i] = commands[i].label;
            const int w = std::min(106, bar.w);
            actions_.button(ui, {bar.x, bar.y, w, bar.h}, std::span(labels_).first(count), -1,
                            w < 78 ? "More" : "Actions", false);
            return w;
        }
        for (auto command : commands) {
            const auto title = width < 78 ? command.compact : command.label;
            if (ui.button({bar.x, bar.y, width - 3, bar.h}, title)) (session.*command.invoke)();
            bar.x += width;
        }
        return count * width - 3;
    }
    int settings(Surface& ui, Box bar, const DebugLaunch& launch, bool available, bool building, auto start) {
        static constexpr std::string_view destinations[]{"In editor", "Separate window"};
        static constexpr std::string_view backends[]{"OpenGL", "Vulkan"};
        const bool vulkan = launch.backend == GraphicsBackend::Vulkan;
        const int run = bar.w >= 326 ? 126 : bar.w >= 228 ? 72 : 28;
        const auto title = run == 28 ? (building ? "..." : "F5") :
                           building ? "Building" : run == 72 ? "Run   F5" : "Debug game   F5";
        if (ui.button({bar.x, bar.y, run, bar.h}, title, false, available && !building)) start();
        const int gap = run == 28 ? 3 : 8;
        const int x = bar.x + run + gap;
        const int room = bar.w - run - gap;
        if (room < 117) {
            static constexpr std::string_view modes[]{"Editor / OpenGL", "Window / OpenGL", "Editor / Vulkan", "Window / Vulkan"};
            const int mode = int(!launch.embedded) + 2 * int(vulkan);
            const auto caption = room < 52 ? "+" : room < 84 ? "View" : "Options";
            combined_.button(ui, {x, bar.y, room, bar.h}, std::span(modes).first(ALPHA_DEBUG_VULKAN ? 4 : 2),
                             mode, caption, false, !building);
            return bar.w;
        }
        const int api = room < 144 ? 44 : std::min(92, (room - 4) / 2);
        const int target = std::min(106, room - api - 4);
        const auto output = launch.embedded ? (target < 87 ? "Editor" : "In editor") : "Window";
        destination_.button(ui, {x, bar.y, target, bar.h}, destinations, !launch.embedded, output, false, !building);
        backend_.button(ui, {x + target + 4, bar.y, api, bar.h}, backends, vulkan,
                        api < 65 ? (vulkan ? "VK" : "GL") : "", false, !building && ALPHA_DEBUG_VULKAN);
        return run + gap + target + 4 + api;
    }

  public:
    void beginFrame() {
        destination_.beginFrame();
        backend_.beginFrame();
        combined_.beginFrame();
        actions_.beginFrame();
    }
    bool choosing() const {
        return destination_.active() || backend_.active() || combined_.active() || actions_.active();
    }
    void drawMenus(Surface& ui, Window* window, DebugSession& session, DebugLaunch& launch) {
        if (const int target = destination_.draw(ui, window); target >= 0)
            launch.embedded = target == 0;
        if (const int api = backend_.draw(ui, window); api >= 0)
            launch.backend = api == 0 ? GraphicsBackend::OpenGL : GraphicsBackend::Vulkan;
        if (const int mode = combined_.draw(ui, window); mode >= 0) {
            launch.embedded = mode % 2 == 0;
            launch.backend = mode < 2 ? GraphicsBackend::OpenGL : GraphicsBackend::Vulkan;
        }
        if (const int action = actions_.draw(ui, window); action >= 0)
            (session.*commands_[action].invoke)();
    }
    void draw(Surface& ui, Box bar, DebugSession& session, const DebugLaunch& launch,
              bool available, bool building, auto start) {
        const bool active = session.active();
        const int used = active ? controls(ui, bar, session) : settings(ui, bar, launch, available, building, start);
        const int width = bar.w - used - 6;
        if (width < 40) return;
        auto title = session.status();
        if (active) title = std::string(session.inLua() ? "Lua   " : "C++   ") + title;
        else if (!building && title == "Ready")
            title = width >= 345 ? "C++ / Lua    Click a line number to set a breakpoint" :
                    width >= 65 ? "C++ / Lua" : "";
        ui.text({bar.x + used + 6, bar.y, width, bar.h}, title, Palette::secondary);
    }
};
}
