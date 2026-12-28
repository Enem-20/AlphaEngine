#pragma once

#include "Console.hpp"
#include "ProfilerPanel.hpp"
#include "TerminalPanel.hpp"
#include <filesystem>

namespace Editor {

class ConsoleDock {
    using Window = Alpha::Engine::Window;
    Surface& ui_;
    const std::filesystem::path& directory_;
    ConsolePanel console_;
    TerminalPanel terminal_;
    std::string pendingCommand_;
    ProfilerPanel profiler_;
    enum class Tab { Console, Output, Terminal, Profiler };
    Tab tab_{Tab::Console};
    bool dockedTerminal_{};

    void queue(std::string command) {
        if (!command.empty())
            pendingCommand_ = std::move(command);
    }
    void select(Tab tab) {
        tab_ = tab;
        if (tab == Tab::Terminal) terminal_.activate();
    }
    void tabs(Box box, bool output, bool terminal) {
        const int count = 2 + int(output) + int(terminal);
        const int width = std::min(84, (box.w - 3) / count - 3);
        int x = box.x + 3;
        auto button = [&](Tab tab, std::string_view label) {
            if (ui_.button({x, box.y + 2, width, 22}, label, tab_ == tab)) select(tab);
            x += width + 3;
        };
        button(Tab::Console, "Console");
        if (output) button(Tab::Output, "Output");
        if (terminal) button(Tab::Terminal, "Terminal");
        button(Tab::Profiler, "Profiler");
    }
    void drawConsole(Box box, bool output, Window* window) {
        queue(console_.draw(ui_, box, output, window));
    }
    void showConsole(Box box, bool output, Window* window, bool ownTabs = true, bool terminal = true) {
        if (!output && box.w >= 135 && box.h >= 73 && ownTabs) {
            tabs(box, false, terminal);
            box.y += 27;
            box.h -= 27;
        }
        if (!output && tab_ == Tab::Profiler) {
            profiler_.draw(ui_, box);
            return;
        }
        if (!output && terminal && tab_ == Tab::Terminal) {
            terminal_.draw(ui_, box, directory_);
            return;
        }
        drawConsole(box, output, window);
    }

public:
    ConsoleDock(Surface& ui, Output& output, const std::filesystem::path& directory)
        : ui_(ui), directory_(directory), console_(output) {}

    ConsolePanel& console() { return console_; }
    [[nodiscard]] auto profile(Alpha::Engine::Runtime& runtime) { return profiler_.frame(runtime); }
    bool terminalFocused() const { return terminal_.focused(); }
    bool focused() const { return terminalFocused() || console_.focused(); }

    void begin(bool modal, bool terminalShortcut) {
        const bool blur = modal || ui_.mouse.pressed;
        terminal_.begin(blur || terminalShortcut);
        console_.begin(blur);
    }
    void events(const std::vector<TextInput::Input>& input, Window* window, bool terminalShortcut) {
        if (terminalFocused())
            terminal_.events(input, window);
        else if (!terminalShortcut && console_.focused())
            queue(console_.events(input, window));
    }
    std::string takeCommand() { return std::exchange(pendingCommand_, {}); }
    std::string finish() {
        console_.finish();
        terminal_.finish();
        return console_.takeDiagnostic();
    }
    void toggleTerminal() { select(tab_ == Tab::Terminal ? Tab::Console : Tab::Terminal); }

    void drawPanes(const auto& frame, Window* window, bool modal) {
        const auto terminalBox = frame.pane("Terminal");
        const bool terminalVisible = terminalBox.w > 0 && terminalBox.h > 0;
        showConsole(frame.pane("Console"), false, window, true, !frame.drawing.terminalDock);
        drawConsole(frame.pane("Output"), true, window);
        if (terminalVisible) {
            if (!dockedTerminal_ && !modal)
                terminal_.activate();
            terminal_.draw(ui_, terminalBox, directory_);
        }
        dockedTerminal_ = terminalVisible;
    }

    void draw(int x, int y, int w, Window* window, auto& style, bool playing, bool scriptActive, auto action) {
        dockedTerminal_ = false;
        const int h = ui_.height - y - 23;
        ui_.fill({x, y, w, h}, Palette::background);
        if (style.tabs(ui_, {x, y, w, h}, !playing, action))
            return;
        const bool customTabs = style.hasTabs();
        if (customTabs) {
            const bool output = tab_ == Tab::Output;
            if (ui_.button({x + w - 76, y + 2, 73, 22}, output ? "Console" : "Output", output))
                select(output ? Tab::Console : Tab::Output);
        } else {
            tabs({x, y, w, h}, true, true);
            if (w >= 430 &&
                ui_.button({x + w - 75, y + 2, 70, 22}, "Reload", false, !playing && !scriptActive))
                action("Reload");
        }
        showConsole({x, y + 27, w, h - 27}, tab_ == Tab::Output, window, customTabs);
    }
};
}
