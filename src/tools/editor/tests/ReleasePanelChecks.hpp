#pragma once

#include "PlatformPanel.hpp"

namespace Editor {
inline Status checkReleasePanel(Surface& ui, const std::filesystem::path& root) {
    std::error_code ec;
    std::filesystem::create_directories(root / "android", ec);
    if (ec) return fail("Cannot prepare release panel check");
    Alpha::IO::OutputFile(root / "android/Build.cmake") << "# APK driver\n";
    constexpr auto catalog = R"({
        "host":"linux","features":{"A":"Feature"},
        "targets":{"linux":{"name":"Linux","entry":"DESKTOP","arch":"x86_64","facts":{},
                    "options":{"A":{"default":"ON","modes":"ON,OFF"}}}}
    })";
    if (auto s = writeDocumentFile(root / "editor.platforms.json", catalog); !s) return s;
    constexpr auto ordinary = R"({"profiles":{},"active":{},"build":["linux"]})";
    if (auto s = writeDocumentFile(root / "game.platforms.json", ordinary); !s) return s;
    PlatformProfiles profiles;
    if (auto s = profiles.open(root, root); !s) return s;
    PlatformPanel panel;
    if (auto s = panel.open(root, root); !s) return s;
    auto click = [&](int x, int y, std::string text = {}) {
        ui.begin(nullptr);
        ui.mouse = {.x = float(x), .y = float(y), .pressed = true, .inside = true};
        std::vector<TextInput::Input> events;
        if (!text.empty()) events.push_back({{}, std::move(text)});
        return panel.draw(ui, events, nullptr);
    };
    auto choose = [&](int y, int option) { return click(700, y) && click(700, y + 26 + 24 * option); };
    auto start = [&] { return click(1150, 784); };
    auto apply = [&] { return click(1110, 24); };

    if (!click(140, 100) || !click(140, 130) || !click(320, 694) || !start() ||
        panel.releasesSaved() || panel.releaseRequested() || panel.buildRequested())
        return fail("An empty release selection started a build");
    // Android only. Removing either ABI must also disable the universal APK.
    if (!click(112, 133) || !click(448, 98) || !click(654, 98) || !click(448, 128) || !apply() ||
        panel.releasesSaved() || !click(448, 98) || !click(700, 248) || !start() || panel.releaseRequested())
        return fail("Empty ABI selection persisted or menu click reached Build Releases");
    if (!choose(158, 3) || !choose(188, 12) || !click(448, 218) || !choose(248, 3) || !choose(308, 1) ||
        !apply() || panel.releasesSaved())
        return fail("An incomplete keystore was accepted");
    if (!click(700, 338) || !panel.typing() || !click(700, 368, "keys/test release.jks") ||
        !panel.typing() || !click(1110, 24, "test.alias") || !panel.releasesSaved() || panel.saved())
        return fail("Cannot apply release settings without changing the ordinary profiles");
    ReleaseSettings saved;
    if (auto s = saved.open(root, profiles); !s) return s;
    if (!saved.androidEnabled() || saved.targets.front().enabled || !saved.validate())
        return fail("Android-only release choice was lost");
    GameBuildPlan::Args args;
    saved.arguments(args);
    for (auto option : {"ARM64=ON", "ARMV7=OFF", "UNIVERSAL=OFF", "MIN_API=24", "TARGET_API=33", "LUAJIT=OFF",
                        "OPTIMIZATION=SIZE", "SIGNING=KEYSTORE", "KEYSTORE=keys/test release.jks", "KEY_ALIAS=test.alias"})
        if (!std::ranges::contains(args, std::string("-DALPHA_ANDROID_") + option))
            return fail(std::string("Lost Android release option ") + option);

    panel = PlatformPanel{};
    if (auto s = panel.open(root, root, {}, true); !s) return s;
    if (!click(654, 98) || !click(448, 128) || !choose(308, 0) || !choose(158, 14) ||
        !click(290, 24) || start() || !panel.releaseRequested() || !panel.releasesSaved() || panel.buildRequested())
        return fail("Switching tabs lost unsaved release options or started Build Game");
    if (auto s = saved.open(root, profiles); !s) return s;
    const auto& a = saved.android;
    if (!a.armv7 || !a.arm64 || !a.universal || a.minApi != 35 || a.targetApi != 35 || a.customKey ||
        !a.keystore.empty() || !a.keyAlias.empty())
        return fail("Release launch did not save both ABIs, API limits and debug signing");
    panel = PlatformPanel{};
    if (auto s = panel.open(root, root, {}, true); !s) return s;
    if (!click(140, 694) || !click(1210, 24) || click(1210, 24) || panel.releasesSaved())
        return fail("Release discard confirmation failed");
    if (auto s = saved.open(root, profiles); !s) return s;
    auto unchanged = readDocumentFile(root / "game.platforms.json");
    if (saved.targets.front().enabled || !unchanged || *unchanged != ordinary)
        return fail("Discard modified release choices or ordinary profiles");
    if (!profiles.clone("linux", "android")) return fail("Cannot create desktop test profile");
    if (auto s = saved.open(root, profiles); !s) return s;
    if (!saved.androidEnabled() || saved.targets.size() != 3 ||
        std::ranges::none_of(saved.targets, [](const auto& t) {
            return t.id != "android" && t.profileId() == "android" && !t.enabled;
        }))
        return fail("Desktop profile shadows Android APK selection");
    auto packages = saved.packages(profiles);
    if (packages.size() != 1 || packages.front().id != "android")
        return fail("Configure lists ordinary desktop profiles as packages");
    saved.manifest = true;
    saved.targets = {{"linux","Linux",true},{"megadrive","Sega Mega Drive / Genesis",false}};
    packages = saved.packages(profiles);
    if (packages.size() != 1 || packages.front().id != "megadrive" || packages.front().enabled)
        return fail("Configure lost an optional console release or selected it without permission");

    if (!profiles.clone("linux", "megadrive")) return fail("Cannot create desktop Mega Drive test profile");
    const auto scene = root / "assets/scenes/Tile Room.json";
    std::filesystem::create_directories(scene.parent_path(), ec);
    if (auto s = writeDocumentFile(scene, "{}"); !s) return s;
    for (auto dir : {"components", "systems"}) std::filesystem::create_directories(root / "src" / dir, ec);
    for (auto path : {"components/Motion.hpp", "systems/MoveSystem.hpp", "systems/VisitorRules.hpp", "systems/A.graph.hpp"})
        if (auto s = writeDocumentFile(root / "src" / path, "#pragma once"); !s) return s;
    panel = PlatformPanel{};
    if (auto s = panel.open(root, root, {}, true, scene); !s) return s;
    const auto cartridge = root / "game.megadrive.json";
    if (GameBuildPlan::file(cartridge) || !click(140, 66) || !click(448, 158) || !click(448, 188) ||
        GameBuildPlan::file(cartridge) || !apply() || !panel.releasesSaved())
        return fail("Mega Drive setup did not wait for an explicit request or failed to save");
    auto md = readDocumentFile(cartridge);
    if (!md || !md->contains("assets/scenes/Tile Room.json") || !md->contains("Motion") || !md->contains("MoveSystem"))
        return fail("The Mega Drive cartridge lost its project-relative scene");
    if (auto s = saved.open(root, profiles); !s) return s;
    if (!saved.androidEnabled() || !saved.cartridgeEnabled() || saved.packages(profiles).size() != 2 ||
        std::ranges::none_of(saved.targets, [](const auto& t) { return t.id == "profile:megadrive" && !t.enabled; }) ||
        saved.createCartridge(scene))
        return fail("The shared scene package disrupted another release or overwrote an existing manifest");
    args.clear();
    saved.arguments(args);
    if (!std::ranges::contains(args, std::string("-DALPHA_RELEASE_MEGADRIVE=ON")))
        return fail("The release driver was not asked to build the cartridge");
    constexpr auto custom = R"({"scene":"assets/scenes/Tile Room.json","omitted":["Motion"],"capacity":17,"extra":{"key":81}})";
    if (auto s = writeDocumentFile(cartridge, custom); !s) return s;
    panel = PlatformPanel{};
    if (auto s = panel.open(root, root, {}, true, scene); !s) return s;
    if (!click(610, 66) || !click(448, 158) || !click(448, 218) || !apply())
        return fail("Cannot configure shared sources");
    md = readDocumentFile(cartridge);
    if (!md || !md->contains("VisitorRules") || !md->contains("omitted") || !md->contains("81") ||
        !md->contains("17") || md->contains("components") || md->contains("A.graph"))
        return fail("Source selection changed the rest of the Mega Drive configuration");
    if (auto s = writeDocumentFile(cartridge, custom); !s) return s;
    if (!click(448, 188) || !apply()) return fail("Cannot test stale manifest handling");
    if (auto disk = readDocumentFile(cartridge); !disk || *disk != custom)
        return fail("Source selection overwrote a concurrent edit");
    ui.begin(nullptr);
    return {};
}
}
