#pragma once

#include "DialogueGraph.hpp"
#include "StudioFiles.hpp"

namespace Editor {
class DialogueStudio {
    ScriptInspector editor_;
    DialogueGraph graph_;
    bool active_{}, closing_{};

    void close() {
        if (dirty()) closing_ = true;
        else active_ = false;
    }
    void confirm(Surface& ui, Window* window) {
        ui.text({12, 8, 215, 26}, "Unsaved dialogue changes", Palette::warning);
        if (ui.button({235, 8, 70, 26}, "Save", true, editor_.editable())) {
            editor_.save();
            closing_ = false;
            if (!dirty()) active_ = false;
        }
        if (ui.button({312, 8, 82, 26}, "Discard")) active_ = false;
        if (ui.button({401, 8, 76, 26}, "Cancel") || (window && window->isKeyPressed(Key::Escape)))
            closing_ = false;
    }

  public:
    Status open(const std::filesystem::path& path, StudioFiles& files) {
        if (!DialogueGraph::matches(path)) return fail("Choose a dialogue JSON file");
        if (auto result = files.check(path); !result) return result;
        // Linked locales may be updated in the same transaction. Check the real write set
        // again on save in case the workspace has acquired a new draft in the meantime.
        if (auto profile = DialogueProfile::load(path, files.storage().read))
            for (const auto& locale : profile->locales)
                if (auto result = files.check(locale); !result) return result;
        editor_.singleFile([&files](const auto& file) {
            if (auto result = files.check(file); !result) return result;
            return files.requireEdit(file);
        }, &files.storage());
        editor_.onSaved([&files](const auto& file) { files.written(file); });
        editor_.browse(path);
        if (!DialogueGraph::editing(editor_)) return fail(editor_.info);
        active_ = true;
        return {};
    }
    bool active() const { return active_; }
    bool dirty() const { return editor_.pending(); }
    bool typing() const { return active_ && !closing_ && !graph_.menuActive(); }
    const auto& editPath() const { return editor_.document().path; }
    auto takeCheckout() { return graph_.takeCheckout(); }

    void draw(Surface& ui, const std::vector<TextInput::Input>& events, Window* window, float) {
        ui.fill({0, 0, ui.width, ui.height}, Palette::background);
        ui.fill({0, 0, ui.width, 40}, Palette::panel);
        if (closing_) return confirm(ui, window);
        const bool menu = graph_.menuActive();
        const auto pointer = ui.mouse;
        auto gestures = ui.gestures;
        if (menu) {
            ui.mouse = {};
            ui.gestures = {};
        } else {
            if (ui.mouse.pressed) graph_.blur();
            for (const auto& event : events) {
                if (!graph_.handle(editor_, event)) editor_.input(event, window);
                if (!editor_.active) {
                    editor_.active = true;
                    return close();
                }
            }
            if (ui.mouse.pressed && !editor_.press()) ui.mouse.pressed = false;
        }
        ui.text({12, 6, ui.width - 110, 28}, "Dialogue    /    " + editPath().filename().string() +
                (dirty() ? " *" : ""), Palette::heading);
        if (ui.button({ui.width - 86, 6, 76, 28}, "Close")) return close();
        const int split = ui.width - std::clamp(ui.width / 3, 385, 650);
        editor_.draw(ui, split, menu ? nullptr : window);
        graph_.draw(editor_, ui, {0, 40, split - 3, ui.height - 64}, true);
        ui.text({10, ui.height - 23, ui.width - 20, 22}, editor_.info, Palette::secondary);
        ui.mouse = pointer;
        ui.gestures = std::move(gestures);
        if (graph_.menuActive()) graph_.drawMenu(editor_, ui, menu ? window : nullptr);
    }
};
} // namespace Editor
