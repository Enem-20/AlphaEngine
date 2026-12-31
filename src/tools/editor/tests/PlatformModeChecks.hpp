#pragma once

#include "PlatformPanel.hpp"

namespace Editor {
inline Status checkPlatformModes(Surface& ui, const std::filesystem::path& root) {
    constexpr auto catalog = R"({
        "host":"local",
        "features":{"A":"Alpha","B":"Beta","C":"Fixed","D":"Disabled","E":"Missing","F":"Required"},
        "targets":{"local":{"name":"Local","entry":"DESKTOP","arch":"x86_64","facts":{},"options":{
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
    auto compiler = [&](int y, int option) { return click(702, y) && click(702, y + 26 + option * 24); };
    if (!click(1170, 66) || !compiler(340, 3) || !compiler(370, 2) || !compiler(400, 1) || !apply())
        return fail("Cannot apply compiler choices");
    PlatformProfiles tuned;
    if (auto result = tuned.open(root, root); !result) return result;
    if (!tuned.clone("local", "copy") || !tuned.profiles.at("local").overrides.empty())
        return fail("Cannot clone a profile with compiler settings only");
    GameBuildPlan plan(Editor::project, tuned);
    plan.recipes.at("local").error.clear();
    auto flags = [](const auto& job, auto cpu, auto optimization, auto lto) {
        return std::ranges::contains(job.configure, std::string("-DALPHA_CPU=") + cpu) &&
               std::ranges::contains(job.configure, std::string("-DALPHA_OPTIMIZATION=") + optimization) &&
               std::ranges::contains(job.configure, std::string("-DALPHA_LTO=") + lto);
    };
    if (!flags(plan.job(Editor::project, tuned, "copy"), "X86_64_V3", "SPEED", "ON") ||
        !flags(plan.debug(Editor::project, tuned), "X86_64_V3", "DEBUG", "OFF"))
        return fail("Compiler choices did not survive saving, cloning or debug setup");
    if (!compiler(340, 0) || !compiler(370, 0) || !compiler(400, 0) || !apply())
        return fail("Cannot reset compiler choices");
    PlatformProfiles reset;
    if (auto result = reset.open(root, root); !result) return result;
    if (!flags(plan.job(Editor::project, reset, "local"), "DEFAULT", "AUTO", "AUTO"))
        return fail("Default build would reuse cached compiler settings");
    tuned.targets.at("local").port["arch"] = "aarch64";
    for (const auto& arg : plan.job(Editor::project, tuned, "local").configure)
        if (arg.starts_with("-DALPHA_CPU=") || arg.starts_with("-DALPHA_OPTIMIZATION=") || arg.starts_with("-DALPHA_LTO="))
            return fail("Desktop x86-64 options leaked into an ARM build");
    if (!compiler(340, 5) || !apply()) return fail("Cannot select Native CPU on the host");
    PlatformProfiles native;
    if (auto result = native.open(root, root); !result) return result;
    if (!flags(plan.job(Editor::project, native, "local"), "NATIVE", "AUTO", "AUTO"))
        return fail("Native CPU selection was lost");
    native.host = "other";
    if (plan.job(Editor::project, native, "local").error.empty())
        return fail("Native CPU accepted for a cross build");
    ui.begin(nullptr);
    return {};
}
}
