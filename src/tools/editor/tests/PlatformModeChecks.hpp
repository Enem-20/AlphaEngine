#pragma once

#include "PlatformPanel.hpp"

namespace Editor {
inline Status checkPlatformModes(Surface& ui, const std::filesystem::path& root) {
    constexpr auto catalog = R"({
        "host":"local",
        "features":{"A":"Alpha","B":"Beta","C":"Fixed","D":"Disabled","E":"Missing","F":"Required"},
        "targets":{"local":{"name":"Local","facts":{},"options":{
            "A":{"default":"ON","modes":"ON,PORTABLE,OFF"},
            "B":{"default":"PORTABLE","modes":"ON,PORTABLE,OFF"},
            "C":{"default":"PORTABLE","modes":"PORTABLE"},
            "D":{"default":"OFF","modes":"ON,PORTABLE,OFF"},
            "E":{"default":"OFF","modes":"OFF"},
            "F":{"default":"ON","modes":"ON,PORTABLE"}
        }}}
    })";
    if (auto result = writeDocumentFile(root / "editor.platforms.json", catalog); !result) return result;
    PlatformPanel panel;
    if (auto result = panel.open(root, root); !result) return result;
    auto click = [&](int x, int y) {
        ui.begin(nullptr);
        ui.mouse = {.x = float(x), .y = float(y), .pressed = true, .inside = true};
        return panel.draw(ui, std::span<const TextInput::Input>{}, nullptr);
    };
    auto row = [](char key) { return 130 + (key - 'A') * 30; };
    auto open = [&](char key) { return click(702, row(key)); };
    auto toggle = [&](char key) { return click(450, row(key)); };
    auto choose = [&](char key, int option) { return open(key) && click(702, row(key) + 26 + option * 24); };
    auto apply = [&] { return click(1110, 22); };
    if (!open('A') || !click(1210, 22) || !open('A') || !toggle('B') ||
        !choose('A', 0) || !apply() || panel.saved())
        return fail("Dismissing a module menu changed the platform or clicked through");
    if (!choose('A', 1) || !choose('B', 0) || !open('C') || !open('D') || !toggle('D') ||
        !toggle('E') || !toggle('F') || !choose('F', 1) || !apply() || !panel.saved())
        return fail("Cannot apply module choices");
    PlatformProfiles saved;
    if (auto result = saved.open(root, root); !result) return result;
    if (saved.mode("local", "A") != "PORTABLE" || saved.mode("local", "B") != "ON" ||
        saved.mode("local", "C") != "PORTABLE" || saved.mode("local", "D") != "PORTABLE" ||
        saved.mode("local", "E") != "OFF" || saved.mode("local", "F") != "PORTABLE")
        return fail("Platform module choices, disabled modes and checkboxes interfered");
    ui.begin(nullptr);
    return {};
}
}
