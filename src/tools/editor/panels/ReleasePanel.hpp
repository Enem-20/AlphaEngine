#pragma once

#include "DropdownButton.hpp"
#include "ReleaseSettings.hpp"
#include "TextInput.hpp"

namespace Editor {
// Release targets belong to the project's packaging plan. Keep their state and
// the two signing fields separate from Configure's profiles and compiler menus.
class ReleasePanel {
    enum class Choice { Minimum, Target, Optimization, Signing };
    enum class Field { None, Keystore, Alias };
    ReleaseSettings settings_;
    Choice choice_{};
    Field focus_{};
    CodeDocument keystore_, alias_;
    int pathLeft_{}, aliasLeft_{}, first_{}, offset_{};
    ScrollBar targetsBar_, optionsBar_;
    ScrollBar sourcesBar_;
    int sourcesOffset_{};
    bool showingSources_{};
    std::string highlighted_;
    static constexpr int line = 30;

    static bool toggle(Surface& ui, Box row, std::string_view title, bool& on, bool enabled) {
        if (enabled && ui.hover(row)) ui.fill(row, Palette::section);
        const bool clicked = enabled && ui.click(row);
        if (clicked) on = !on;
        Box mark{row.x + 6, row.y + 5, 17, 17};
        ui.fill(mark, on && enabled ? Palette::accent : Palette::inset);
        ui.outline(mark, enabled ? Palette::focus : Palette::divider);
        if (on) ui.text(mark, "x", enabled ? Palette::text : Palette::disabled, true);
        ui.text({row.x + 32, row.y, row.w - 36, row.h}, title, enabled ? Palette::text : Palette::disabled);
        return clicked;
    }
    void platforms(Surface& ui, Box box, bool writable, auto&& changed) {
        ui.fill(box, Palette::surface);
        ui.text({box.x + 10, box.y, box.w - 20, 28}, "Release targets", Palette::heading);
        const int foot = box.y + box.h;
        const int half = (box.w - 26) / 2;
        const bool all = ui.button({box.x + 10, foot - 84, half, 26}, "All", false, writable);
        const bool none = ui.button({box.x + 16 + half, foot - 84, half, 26}, "None", false, writable);
        if (all || none)
            for (auto& item : settings_.targets)
                if (std::exchange(item.enabled, all) != all) changed();
        Box list{box.x + 4, box.y + 36, box.w - 8, box.h - 126};
        const int rows = list.h / line, count = int(settings_.targets.size());
        first_ += ui.scroll(list);
        targetsBar_.vertical(ui, list, rows, count, first_);
        for (int i = first_; i < std::min(count, first_ + rows); ++i) {
            auto& item = settings_.targets[i];
            Box row{list.x, list.y + (i - first_) * line, list.w - ScrollBar::thickness, 27};
            if (item.id == highlighted_) ui.fill(row, Palette::selection);
            if (toggle(ui, row, item.title, item.enabled, writable)) changed();
        }
        const auto selected = std::ranges::count_if(settings_.targets, [](const auto& t) { return t.enabled; });
        ui.text({box.x + 10, foot - 55, box.w - 20, 26},
                std::to_string(selected) + " of " + std::to_string(count) + " selected", Palette::secondary);
        ui.text({box.x + 10, foot - 29, box.w - 20, 26}, "Output   build/dist", Palette::heading);
    }
    void field(Surface& ui, Box box, Field id, CodeDocument& value, int& left, std::string_view hint, bool editable) {
        if (!editable) {
            ui.fill(box, Palette::field);
            TextInput::value(ui, box, value.text, Palette::disabled);
        } else if (TextInput::field(ui, box, value, left, focus_ == id, hint)) {
            focus_ = id;
        }
    }
    void android(Surface& ui, Box box, DropdownButton& menu, bool writable, auto&& changed) {
        static constexpr std::string_view levels[]{"API 21", "API 22", "API 23", "API 24", "API 25", "API 26",
            "API 27", "API 28", "API 29", "API 30", "API 31", "API 32", "API 33", "API 34", "API 35", "API 36"};
        static constexpr std::string_view optimization[]{"Auto", "Balanced (-O2)", "Speed (-O3)", "Size (-Os)"};
        static constexpr std::string_view signing[]{"Debug key", "Custom keystore"};
        auto& a = settings_.android;
        const bool selected = settings_.androidEnabled();
        const bool edit = selected && writable;
        if (!edit || !a.customKey) focus_ = Field::None;
        const int rows = box.h / line, count = a.customKey ? 14 : 10;
        offset_ += ui.scroll(box);
        optionsBar_.vertical(ui, box, rows, count, offset_);
        if (count > rows) box.w -= ScrollBar::thickness + 6;
        const int x = box.x + 6, width = box.w - 12;
        const int label = std::min(190, width / 2);
        auto row = [&](int i) { return Box{x, box.y + line * (i - offset_), width, 28}; };
        auto shown = [&](int i) { return i >= offset_ && i < offset_ + rows; };
        auto section = [&](int i, std::string_view title) {
            if (!shown(i)) return;
            auto r = row(i);
            ui.fill({box.x, r.y, box.w, r.h}, Palette::section);
            ui.text({x + 4, r.y, width - 4, r.h}, title, Palette::heading);
        };
        auto caption = [&](int i, std::string_view title) {
            auto r = row(i);
            ui.text({x + 4, r.y, label - 8, r.h}, title, edit ? Palette::secondary : Palette::disabled);
            return Box{x + label, r.y + 1, width - label, 26};
        };
        auto hint = [&](int i, std::string_view text) {
            if (shown(i)) ui.text(row(i), text, Palette::muted);
        };
        DropdownButton inactive;
        auto options = [&](int i, Choice which, std::string_view title, std::span<const std::string_view> choices,
                           int value, std::string_view detail = {}) {
            if (!shown(i)) return;
            auto b = caption(i, title);
            b.w = std::min(b.w, 204);
            auto& dropdown = menu.active() && choice_ != which ? inactive : menu;
            dropdown.button(ui, b, choices, value, {}, false, edit);
            if (dropdown.active()) choice_ = which;
            if (!detail.empty() && width >= label + b.w + 280)
                ui.text({b.x + b.w + 15, b.y, width - label - b.w - 15, b.h}, detail, Palette::muted);
        };
        section(0, selected ? "Android APK" : "Select Android to configure APKs");
        if (shown(1)) {
            auto r = row(1);
            r.w = std::min(width / 2, 208);
            if (toggle(ui, r, "ARM64   arm64-v8a", a.arm64, edit)) changed();
            r.x += r.w;
            if (toggle(ui, r, "ARM32   armeabi-v7a", a.armv7, edit)) changed();
            if (!a.arm64 || !a.armv7) a.universal = false;
        }
        if (shown(2) && toggle(ui, row(2), "Also build a universal APK (both ABIs)", a.universal,
                               edit && a.armv7 && a.arm64)) changed();
        options(3, Choice::Minimum, "Minimum API", levels, a.minApi - 21, "Oldest supported Android API");
        options(4, Choice::Target, "Target API", levels, a.targetApi - 21, "Android compatibility behavior");
        if (shown(5) && toggle(ui, row(5), "Use LuaJIT", a.luaJit, edit)) changed();
        options(6, Choice::Optimization, "Optimization", optimization, a.optimization);
        section(7, "APK signing");
        options(8, Choice::Signing, "Sign with", signing, a.customKey);
        if (a.customKey) {
            if (shown(9)) field(ui, caption(9, "Keystore file"), Field::Keystore, keystore_, pathLeft_,
                                "/path/to/release.jks", edit);
            if (shown(10)) field(ui, caption(10, "Key alias"), Field::Alias, alias_, aliasLeft_, "release", edit);
            hint(11, "Set passwords in the editor's environment");
            hint(12, "ALPHA_ANDROID_STORE_PASSWORD");
            hint(13, "ALPHA_ANDROID_KEY_PASSWORD (optional)");
        } else hint(9, "The debug key is for local installs only.");
    }

    void sources(Surface& ui, Box box, bool writable, auto&& changed) {
        auto& model = settings_.sources;
        ui.text({box.x, box.y, box.w, 26}, "Shared C++ headers", Palette::heading);
        if (!model.error.empty()) {
            ui.text({box.x, box.y + line, box.w, 26}, model.error, Palette::error);
            return;
        }
        ui.text({box.x, box.y + line, box.w, 26}, "Not all systems run on the 68000. Check the ROM build.", Palette::secondary);
        box.y += 2 * line;
        box.h -= 2 * line;
        const int count = int(model.rows.size()), visible = box.h / line;
        if (!count) {
            ui.text({box.x, box.y, box.w, 26}, "No headers in src/components or src/systems", Palette::muted);
            return;
        }
        sourcesOffset_ += ui.scroll(box);
        sourcesBar_.vertical(ui, box, visible, count, sourcesOffset_);
        for (int i = sourcesOffset_; i < std::min(count, sourcesOffset_ + visible); ++i) {
            auto& item = model.rows[i];
            const auto label = (item.system ? "System   /   " : "Component   /   ") + item.name +
                               (item.omitted ? "   (omitted)" : item.missing ? "   (missing)" : "");
            Box row{box.x, box.y + (i - sourcesOffset_) * line, box.w - ScrollBar::thickness, 27};
            if (toggle(ui, row, label, item.enabled, writable && !item.omitted && (!item.missing || item.original)))
                changed();
        }
    }

  public:
    Status open(const std::filesystem::path& root, const PlatformProfiles& profiles, std::string_view target = {}) {
        if (auto status = settings_.open(root, profiles); !status) return status;
        if (settings_.hasCartridge()) settings_.sources.open(root / "game.megadrive.json");
        showingSources_ = target == "megadrive";
        highlighted_ = target;
        const auto hit = std::ranges::find(settings_.targets, target, &ReleaseSettings::Target::id);
        if (hit != settings_.targets.end()) first_ = int(hit - settings_.targets.begin());
        keystore_.text = settings_.android.keystore;
        alias_.text = settings_.android.keyAlias;
        return {};
    }
    Status validate() const { return settings_.validate(); }
    Status save() { return settings_.save(); }
    bool hasCartridge() const { return settings_.hasCartridge(); }
    Status createCartridge(const std::filesystem::path& scene) {
        if (auto s = settings_.createCartridge(scene); !s) return s;
        showingSources_ = true;
        highlighted_ = settings_.targets.back().id;
        first_ = int(settings_.targets.size()) - 1;
        return {};
    }
    bool typing() const { return focus_ != Field::None; }
    Status input(const auto& events, Window* window, bool writable, auto&& changed) {
        if (!writable) focus_ = Field::None;
        for (const auto& e : events) {
            if (!typing()) break;
            if (e.key.scancode == Key::Tab) {
                focus_ = focus_ == Field::Keystore ? Field::Alias : Field::Keystore;
                continue;
            }
            if (e.key.scancode == Key::Enter || e.key.scancode == Key::NumpadEnter) {
                focus_ = Field::None;
                break;
            }
            auto& doc = focus_ == Field::Keystore ? keystore_ : alias_;
            auto& value = focus_ == Field::Keystore ? settings_.android.keystore : settings_.android.keyAlias;
            if (!e.text.empty()) TextInput::insert(doc, e.text, true);
            else if (auto s = TextInput::edit(doc, e.key, window, true); !s) return s;
            if (doc.text != value) {
                value = doc.text;
                changed();
            }
        }
        return {};
    }
    void select(int option) {
        auto& a = settings_.android;
        switch (choice_) {
        case Choice::Minimum:
            a.minApi = option + 21;
            a.targetApi = std::max(a.targetApi, a.minApi);
            break;
        case Choice::Target:
            a.targetApi = option + 21;
            a.minApi = std::min(a.minApi, a.targetApi);
            break;
        case Choice::Optimization: a.optimization = option; break;
        case Choice::Signing: a.customKey = option != 0; break;
        }
    }
    void draw(Surface& ui, Box box, DropdownButton& menu, bool writable, auto&& changed) {
        if (ui.mouse.pressed) focus_ = Field::None;
        const int side = std::clamp(box.w / 3, 215, 316);
        platforms(ui, {box.x, box.y, side, box.h}, writable, changed);
        Box right{box.x + side + 20, box.y, box.w - side - 20, box.h};
        const bool apk = std::ranges::any_of(settings_.targets, [](const auto& t) { return t.id == "android"; });
        if (settings_.sources.active()) {
            if (apk) {
                if (ui.button({right.x, right.y, 150, 26}, "Android", !showingSources_)) showingSources_ = false;
                if (ui.button({right.x+158, right.y, 166, 26}, "Mega Drive", showingSources_)) showingSources_ = true;
                right.y += 34;
                right.h -= 34;
            }
            if (showingSources_ || !apk) return sources(ui, right, writable, changed);
        }
        if (apk) {
            android(ui, right, menu, writable, changed);
        } else {
            ui.fill({right.x, right.y, right.w, 28}, Palette::section);
            ui.text({right.x + 10, right.y, right.w - 20, 28},
                    settings_.manifest ? "Project release plan" : "Release profiles", Palette::heading);
            ui.text({right.x, right.y + 36, right.w, 26}, "Select the targets for Build All Releases.", Palette::text);
            ui.text({right.x, right.y + 66, right.w, 26}, "Build Game has its own selection in Configure.", Palette::secondary);
            ui.text({right.x, right.y + 106, right.w, 26}, settings_.manifest
                ? "Add alpha_release_android to game.releases.cmake to enable APKs."
                : "Provide android/Build.cmake to enable APKs.", Palette::muted);
        }
    }
};
}
