#pragma once

#include "Console.hpp"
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
    bool outputTab_{}, terminalTab_{}, dockedTerminal_{};

    void queue(std::string command) {
        if (!command.empty())
            pendingCommand_ = std::move(command);
    }
    void selectTerminal(bool active) {
        terminalTab_ = active;
        if (active) {
            outputTab_ = false;
            terminal_.activate();
        }
    }
    void drawConsole(Box box, bool output, Window* window) {
        queue(console_.draw(ui_, box, output, window));
    }
    void showConsole(Box box, bool output, Window* window, bool ownTabs = true) {
        if (!output && box.w >= 135 && box.h >= 73 && ownTabs) {
            const auto width = terminalTab_ ? 110 : 84;
            if (ui_.button({box.x + 3, box.y + 2, width, 22}, terminalTab_ ? "Editor Console" : "Terminal"))
                selectTerminal(!terminalTab_);
            if (terminalTab_)
                ui_.text({box.x + width + 9, box.y + 2, box.w - width - 12, 22}, "Terminal");
            box.y += 27;
            box.h -= 27;
        }
        if (!output && terminalTab_) {
            terminal_.draw(ui_, box, directory_);
            return;
        }
        drawConsole(box, output, window);
    }

public:
    ConsoleDock(Surface& ui, Output& output, const std::filesystem::path& directory)
        : ui_(ui), directory_(directory), console_(output) {}

    ConsolePanel& console() { return console_; }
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
    void toggleTerminal() { selectTerminal(outputTab_ || !terminalTab_); }

    void drawPanes(const auto& frame, Window* window, bool modal) {
        const auto terminalBox = frame.pane("Terminal");
        const bool terminalVisible = terminalBox.w > 0 && terminalBox.h > 0;
        if (frame.drawing.terminalDock)
            drawConsole(frame.pane("Console"), false, window);
        else
            showConsole(frame.pane("Console"), false, window);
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
            if (ui_.button({x + w - 76, y + 2, 73, 22}, outputTab_ ? "Console" : "Output", outputTab_))
                outputTab_ = !outputTab_;
        } else {
            const auto width = std::min(84, (w - 12) / 3);
            if (ui_.button({x + 3, y + 2, width, 22}, "Console", !outputTab_ && !terminalTab_)) {
                outputTab_ = false;
                selectTerminal(false);
            }
            if (ui_.button({x + width + 6, y + 2, width, 22}, "Output", outputTab_))
                outputTab_ = true;
            if (ui_.button({x + 2 * width + 9, y + 2, width, 22}, "Terminal", !outputTab_ && terminalTab_))
                selectTerminal(true);
            if (w >= 3 * width + 88 &&
                ui_.button({x + w - 75, y + 2, 70, 22}, "Reload", false, !playing && !scriptActive))
                action("Reload");
        }
        showConsole({x, y + 27, w, h - 27}, outputTab_, window, customTabs);
    }
};
}
