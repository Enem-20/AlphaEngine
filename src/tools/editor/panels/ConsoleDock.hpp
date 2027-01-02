#pragma once

#include "Console.hpp"
#include "ConsoleWindows.hpp"
#include "DockPreference.hpp"
#include "ProfilerPanel.hpp"
#include "TerminalPanel.hpp"

namespace Editor {
class ConsoleDock {
    using Window = Alpha::Engine::Window;
    Surface& ui_;
    std::filesystem::path directory_, path_;
    ConsolePanel console_, output_;
    TerminalPanel terminal_;
    ConsoleWindows windows_;
    std::string pendingCommand_;
    ProfilerPanel profiler_;
    Box debugBox_{};
    DockPreference saved_;
    std::string tab_;
    bool dockedTerminal_{}, requested_{}, native_{};

    bool atHome(std::string_view name) const {
        return !windows_.relocated(name) && !windows_.detached(name);
    }
    std::string_view fallback() const {
        if (!relocated("Console")) return "Console";
        if (!relocated("Output")) return "Output";
        return "Profiler";
    }
    void drawPanel(std::string_view name, Surface& ui, Box area, Window* keys,
                   const std::vector<TextInput::Input>& events, bool blocked) {
        const auto pointer = ui.mouse;
        auto gestures = ui.gestures;
        if (blocked) {
            ui.mouse = {};
            ui.gestures = {};
            keys = nullptr;
        }
        const bool blur = blocked || ui.mouse.pressed || (!keys && events.empty());
        if (name == "Terminal") {
            terminal_.begin(blur);
            if (!blocked) terminal_.events(events, keys);
            terminal_.draw(ui, area, directory_);
            terminal_.finish();
        } else {
            auto& panel = name == "Output" ? output_ : console_;
            const bool picking = panel.filtering();
            panel.begin(blur);
            if (!blocked && !picking) queue(panel.events(events, keys));
            if (picking) {
                ui.mouse = {};
                ui.gestures = {};
            }
            queue(panel.draw(ui, area, name == "Output", keys));
            if (!blocked && panel.filtering()) {
                ui.mouse = pointer;
                ui.gestures = gestures;
                if (!picking) ui.mouse.pressed = false;
                panel.drawFilters(ui, picking ? keys : nullptr);
            }
            panel.finish();
        }
        ui.mouse = pointer;
        ui.gestures = std::move(gestures);
    }
    void queue(std::string command) {
        if (!command.empty())
            pendingCommand_ = std::move(command);
    }
    void select(std::string_view tab) {
        tab_ = tab;
        if (tab == "Terminal" && !windows_.detached(tab)) terminal_.activate();
    }
    void drawConsole(Box box, bool output, Window* window) {
        if (relocated(output ? "Output" : "Console")) return;
        if (!windows_.placeholder(ui_, output ? "Output" : "Console", box))
            queue((output ? output_ : console_).draw(ui_, box, output, window));
    }
    void content(Box box, Window* window) {
        if (tab_ == "Debug") debugBox_ = box;
        else if (tab_ == "Profiler") profiler_.draw(ui_, box, window);
        else if (tab_ == "Terminal") {
            if (!windows_.placeholder(ui_, tab_, box)) terminal_.draw(ui_, box, directory_);
        }
        else drawConsole(box, tab_ == "Output", window);
    }
    void standalone(Box box, Window* window, bool terminal, bool profiler) {
        terminal &= !relocated("Terminal");
        if (box.w < 135 || box.h < 73 || (!terminal && !profiler)) {
            drawConsole(box, false, window);
            return;
        }
        const int width = std::min(84, (box.w - 3) / (1 + int(!relocated("Console")) + int(terminal) + int(profiler)) - 3);
        int x = box.x + 3;
        auto button = [&](std::string_view name) {
            const Box title{x, box.y + 2, width, 22};
            if (ui_.button(title, name, tab_ == name)) select(name);
            windows_.tab(ui_, name, title);
            x += width + 3;
        };
        if (tab_ != "Debug" && !(terminal && tab_ == "Terminal") && !(profiler && tab_ == "Profiler"))
            tab_ = relocated("Console") ? "Debug" : "Console";
        if (!relocated("Console")) button("Console");
        if (terminal) button("Terminal");
        if (profiler) button("Profiler");
        button("Debug");
        content({box.x, box.y + 27, box.w, box.h - 27}, window);
    }

public:
    ConsoleDock(Surface& ui, Output& output, const std::filesystem::path& directory, std::filesystem::path preference)
        : ui_(ui), directory_(directory), path_(std::move(preference)), console_(output), output_(output),
          saved_(DockPreference::load(path_)), tab_(saved_.tab) {
        profiler_.restore(saved_.view, saved_.hottest);
    }

    void builds(const BuildReport& report) { profiler_.builds(report); }
    ConsolePanel& console() { return console_; }
    ConsolePanel& output() { return output_; }
    void trackTabs(std::function<void(std::string_view, Box)> callback) {
        windows_.trackTabs(std::move(callback));
    }
    bool detached(std::string_view name) const { return windows_.detached(name); }
    void detach(std::string_view name) { windows_.detach(name); }
    void dock(std::string_view name) { windows_.dock(name); }
    bool relocated(std::string_view name) const { return windows_.relocated(name); }
    void relocated(std::string_view name, bool moved) {
        if (relocated(name) == moved) return;
        windows_.relocated(name, moved);
        if (moved && name == tab_) select(fallback());
        if (name == "Terminal") dockedTerminal_ = false;
        requested_ = true;
    }
    bool relocatedTyping(std::string_view name) const {
        if (!relocated(name) || detached(name)) return false;
        if (name == "Terminal") return terminal_.focused();
        const auto& panel = name == "Output" ? output_ : console_;
        return panel.focused() || panel.filtering();
    }
    void drawRelocated(std::string_view name, Box area, Window* keys,
                       const std::vector<TextInput::Input>& events, bool blocked) {
        if (!relocated(name) || (blocked && detached(name)) || windows_.placeholder(ui_, name, area)) return;
        drawPanel(name, ui_, area, keys, events, blocked);
    }
    bool menuActive() const { return windows_.menuActive(); }
    void closeMenu() { windows_.closeMenu(); }
    void drawMenu(const Window* window) { windows_.drawMenu(ui_, window); }
    bool filtering() const {
        return (atHome("Console") && console_.filtering()) || (atHome("Output") && output_.filtering());
    }
    void drawFilters(Window* window) {
        if (atHome("Console")) console_.drawFilters(ui_, window);
        if (atHome("Output")) output_.drawFilters(ui_, window);
    }
    Status drawFloating(Runtime& runtime, float dt, bool blocked) {
        auto content = [&](std::string_view name, Surface& ui, Window* window, const auto& events) {
            drawPanel(name, ui, {0, 0, ui.width, ui.height}, window, events, blocked);
        };
        return windows_.draw(runtime, ui_, dt, content, [&](auto name) { activate(name); });
    }
    Box debugBox() const { return debugBox_; }
    [[nodiscard]] auto profile(Alpha::Engine::Runtime& runtime, std::string_view scene = {}, bool unsaved = false) {
        return profiler_.frame(runtime, scene, unsaved);
    }
    auto profilePlay(Alpha::Engine::Runtime& runtime, const auto& play, auto&& tick) {
        return profiler_.world().tick(ui_, runtime, play.playing(), !play.paused || play.step, tick);
    }
    bool terminalFocused() const { return atHome("Terminal") && terminal_.focused(); }
    bool focused() const {
        return terminalFocused() || (atHome("Console") && console_.focused()) ||
               (atHome("Output") && output_.focused());
    }
    void prepare(auto& frame) {
        frame.dockTab = tab_;
        frame.dockRequested = requested_ || native_;
        frame.hiddenDockTabs = {relocated("Console"), relocated("Output"), relocated("Terminal")};
        if (relocated("Terminal")) frame.terminalToggle = false;
    }
    bool activate(std::string_view name) {
        if (!DockPreference::valid(name) || name == "History" || relocated(name)) return false;
        select(name);
        requested_ = true;
        return true;
    }
    void restoreTabs(DockGroups& groups) {
        for (const auto& place : saved_.layout) {
            if (place.id.empty()) continue;
            auto& group = groups.at(place.site);
            group.tabs.push_back(place.id);
            if (place.selected) group.select(place.id);
            relocated(place.id, true);
        }
    }
    Alpha::Engine::Status save(const DockGroups* groups = nullptr) {
        auto layout = groups ? DockPreference::capture(*groups) : saved_.layout;
        if (saved_.tab == tab_ && saved_.view == profiler_.view() && saved_.hottest == profiler_.hottest() &&
            saved_.layout == layout) return {};
        DockPreference next{tab_, std::string(profiler_.view()), profiler_.hottest(), std::move(layout)};
        if (auto s = next.save(path_); !s) return s;
        saved_ = std::move(next);
        return {};
    }
    void begin(bool modal, bool terminalShortcut) {
        debugBox_ = {};
        const bool blur = modal || ui_.mouse.pressed;
        if (atHome("Terminal")) terminal_.begin(blur || terminalShortcut);
        if (atHome("Console")) console_.begin(blur);
        if (atHome("Output")) output_.begin(blur);
    }
    void events(const std::vector<TextInput::Input>& input, Window* window, bool terminalShortcut) {
        if (terminalFocused())
            terminal_.events(input, window);
        else if (!terminalShortcut && atHome("Console") && console_.focused())
            queue(console_.events(input, window));
        else if (!terminalShortcut && atHome("Output") && output_.focused())
            queue(output_.events(input, window));
    }
    std::string takeCommand() { return std::exchange(pendingCommand_, {}); }
    std::string finish() {
        windows_.finish(ui_);
        if (atHome("Console")) console_.finish();
        if (atHome("Output")) output_.finish();
        if (atHome("Terminal")) terminal_.finish();
        if (auto message = output_.takeDiagnostic(); !message.empty()) return message;
        return console_.takeDiagnostic();
    }
    void toggleTerminal() {
        if (!relocated("Terminal")) activate(tab_ == "Terminal" ? fallback() : "Terminal");
    }

    void drawPanes(const auto& frame, Window* window, bool modal) {
        native_ = false;
        const auto& active = frame.drawing.dockTab;
        if (frame.dockRequested) requested_ = false;
        if (relocated(active)) {
            // A project with an older Editor.lua can still select an absent tab.
            requested_ = true;
            content(frame.pane(active), window);
        } else if (!requested_ && DockPreference::valid(active)) tab_ = active;
        for (const auto& [name, title] : frame.drawing.dockTitles)
            windows_.tab(ui_, name, title);
        const auto terminalBox = frame.pane("Terminal");
        const auto profilerBox = frame.pane("Profiler");
        debugBox_ = frame.pane("Debug");
        const bool terminalVisible = !relocated("Terminal") && terminalBox.w > 0 && terminalBox.h > 0;
        const auto consoleBox = frame.pane("Console");
        if (consoleBox.w > 0 && active.empty())
            standalone(consoleBox, window, !terminalVisible && !frame.drawing.terminalDock, profilerBox.w <= 0);
        else drawConsole(consoleBox, false, window);
        drawConsole(frame.pane("Output"), true, window);
        profiler_.draw(ui_, profilerBox, window);
        if (terminalVisible && !windows_.placeholder(ui_, "Terminal", terminalBox)) {
            if (!dockedTerminal_ && !modal)
                terminal_.activate();
            terminal_.draw(ui_, terminalBox, directory_);
        }
        dockedTerminal_ = terminalVisible;
    }

    void draw(int x, int y, int w, Window* window, auto& style, bool playing, bool scriptActive, auto action) {
        native_ = true;
        dockedTerminal_ = false;
        if (std::exchange(requested_, false)) style.clearTab();
        const int h = ui_.height - y - 23;
        if (w < 100 || h < 27) return;
        ui_.fill({x, y, w, h}, Palette::background);
        if (tab_ == "History") select(fallback());
        const int count = 5 + style.panelCount() - relocated("Console") - relocated("Output") - relocated("Terminal");
        const bool reload = w >= count * 85 + 80;
        const int width = std::min(84, (w - 3 - (reload ? 76 : 0)) / count - 3);
        int left = x + 3;
        auto button = [&](std::string_view title, bool active) {
            const Box box{left, y + 2, width, 22};
            const bool hit = ui_.button(box, title, active);
            left += width + 3;
            return hit;
        };
        for (std::string_view name : {"Console", "Output", "Terminal", "Profiler", "Debug"}) {
            if (relocated(name)) continue;
            const Box box{left, y + 2, width, 22};
            if (button(name, !style.customTab() && name == tab_)) {
                select(name);
                style.clearTab();
            }
            windows_.tab(ui_, name, box);
        }
        if (reload && ui_.button({x + w - 75, y + 2, 70, 22}, "Reload", false, !playing && !scriptActive))
            action("Reload");
        if (!style.tabs(ui_, {x, y, w, h}, !playing, action, button))
            content({x, y + 27, w, h - 27}, window);
    }
};
}
