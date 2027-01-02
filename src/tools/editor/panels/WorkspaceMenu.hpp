#pragma once

#include "ContextMenu.hpp"
#include "BuildOperation.hpp"
#include <array>

namespace Editor {
class WorkspaceMenu {
    using Menu = ContextMenu<std::string_view>;
    enum Group { File, Edit, Build, View, Tools, Count };
    static constexpr std::string_view names[]{"File", "Edit", "Build", "View", "Tools"};
    Menu menu_;
    Group group_{File};
    Box bar_{}, releases_{};
    static constexpr std::string_view releaseTitle = "Build All Releases", releaseKey = "BuildAllReleases";
    float lastX_{}, lastY_{};

    Box button(int i) const {
        const int start = i * bar_.w / Count;
        return {bar_.x + start, bar_.y, (i + 1) * bar_.w / Count - start, bar_.h};
    }
    void open(int i) {
        group_ = Group((i + Count) % Count);
        auto box = button(group_);
        menu_.open(box.x, box.y + box.h + 1);
    }

  public:
    struct State {
        bool playing, building, canReload, hasFile, extensions;
        bool live{}, releaseBlocked{};
        bool canRelease() const { return !playing && !building && !releaseBlocked; }
    };
    bool active() const { return menu_.active(); }
    bool visible() const { return bar_.w > 0; }
    void beginFrame() { bar_ = releases_ = {}; }
    void bar(Surface& ui, Box box, int space = 0) {
        if (box.w <= 0 || box.h <= 0) return;
        bar_ = ui.absolute(box);
        constexpr int width = 148, gap = 6;
        releases_ = space >= width + 2 * gap && box.h >= 20
            ? Box{bar_.x + bar_.w + gap, bar_.y, width, bar_.h} : Box{};
    }
    std::string_view draw(Surface& ui, Window* window, State state) {
        if (!bar_.w) {
            menu_.close();
            return {};
        }
        using Key = Alpha::Engine::Key;
        auto pressed = [&](Key key) { return window && window->isKeyPressed(key); };
        if (active()) {
            if (pressed(Key::Left)) open(group_ - 1);
            if (pressed(Key::Right)) open(group_ + 1);
            if (pressed(Key::Escape) || (ui.gestures.pressed & RightButton)) menu_.close();
        }
        const bool moved = ui.mouse.x != lastX_ || ui.mouse.y != lastY_;
        lastX_ = ui.mouse.x;
        lastY_ = ui.mouse.y;
        bool opened = false;
        for (int i = 0; i < Count; ++i) {
            auto b = button(i);
            if (ui.click(b)) {
                if (active() && group_ == i) menu_.close();
                else open(i);
                opened = true;
            } else if (active() && group_ != i && moved && ui.hover(b) && !pressed(Key::Left) && !pressed(Key::Right))
                open(i);
            if (active() && group_ == i) ui.fill(b, Palette::accent);
            else if (ui.hover(b)) ui.fill(b, Palette::hover);
            ui.text(b, names[i], Palette::text, true);
        }
        if (releases_.w && ui.button(releases_, releaseTitle, false, state.canRelease() && !active()))
            return releaseKey;
        if (!active()) return {};
        auto list = [&](std::initializer_list<Menu::Item> items) -> std::string_view {
            if (pressed(Key::Down)) menu_.key(MenuKey::Down, items);
            if (pressed(Key::Up)) menu_.key(MenuKey::Up, items);
            if (pressed(Key::Enter) || pressed(Key::NumpadEnter))
                return menu_.key(MenuKey::Accept, items);
            if (opened) ui.mouse.pressed = false;
            return menu_.draw(ui, {0,0,ui.width,ui.height}, items, 266, 110);
        };
        const bool edit = !state.playing;
        switch (group_) {
        case File:
            return list({{edit ? "Save all" : "Save play sources", "Ctrl+Shift+S", "Save", edit || state.hasFile},
                         {"Find file", "Ctrl+O", "FindFile", edit},
                         {"Close file", "Ctrl+W", "CloseFile", state.hasFile},
                         {"Export JSON schemas", {}, "ExportSchemas", edit && !state.building},
                         {"Refresh files", {}, "Refresh", edit}});
        case Edit:
            return list({{"Undo", "Ctrl+Z", "Undo", edit}, {"Redo", "Ctrl+Y", "Redo", edit},
                         {"Find in files", "Ctrl+Shift+F", "FindText", edit},
                         {"Replace in files", "Ctrl+Shift+H", "ReplaceText", edit},
                         {"History", "F8", "History", edit}});
        case Build:
            return list({{edit ? "Build Module" : "Reload C++", "Ctrl+B", "Build", !state.building && (edit || state.canReload)},
                         {"Build Game", "Ctrl+Shift+B", "BuildGame", edit && !state.building},
                         {releaseTitle, {}, releaseKey, state.canRelease()},
                         {"Release Settings", {}, "ReleaseSettings", edit && !state.building},
                         {buildTitle(BuildOperation::Clean), {}, "Clean", edit && !state.building},
                         {buildTitle(BuildOperation::Rebuild), {}, "Rebuild", edit && !state.building},
                         {buildTitle(BuildOperation::Reconfigure), {}, "ResetCMake", edit && !state.building},
                         {"Platforms", "F6", "Platforms", edit && !state.building},
                         {"Test Runner", {}, "TestRunner", edit && !state.building}});
        case View:
            return list({{"Profiler", {}, "Profiler"}, {"ECS Debugger", {}, "ECSDebugger"},
                         {"Frame Debugger", {}, "FrameDebugger"}, {"Debug Draw", {}, "DebugDraw"},
                         {"Code Debugger", {}, "CodeDebugger"}, {"Simulation Debugger", {}, "SimulationDebugger"},
                         {"Editor UI", "F9", "EditorUI", edit},
                         {"Theme", "F4", "Theme", edit},
                         {"Extensions", "F1", "Extensions", edit && state.extensions},
                         {"AI Debugger", {}, "AIDebugger"}});
        case Tools: {
            const bool available = edit && !state.building;
            return list({{"Shader & Render Graph", {}, "ShaderStudio", available},
                         {"Animation Timeline", {}, "AnimationStudio", available},
                         {"Particles", {}, "EffectStudio", available},
                         {"ECS Graph", {}, "BehaviorStudio", available},
                         {"World Editor", {}, "WorldStudio", available},
                         {"Terrain Editor", {}, "TerrainStudio", available},
                         {"Audio Mixer", {}, "AudioStudio", available},
                         {"Input Actions", {}, "InputActionsStudio", available},
                         {"Project Data", {}, "DataStudio", available},
                         {"Version Control", {}, "VersionStudio", available},
                         {"Live reload", state.live ? "On" : "Off", "LiveReload", true}});
        }
        default: return {};
        }
    }
};
}
