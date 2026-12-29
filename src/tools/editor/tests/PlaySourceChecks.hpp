#pragma once

#include "PlaySources.hpp"
#include "ScriptInspector.hpp"

namespace Editor {
inline Status checkPlaySources(const std::filesystem::path& root) {
    using namespace Alpha::Engine;
    for (auto name : {"src/ui.lua", "src/ui/menu.lua", "src/ui/Hud.json", "src/scripts/lua/actor.lua",
                      "src/Move.cpp", "include/Move.hpp", "assets/ui/Main.ui.json", "assets/ui/styles/Dark.style.json"})
        if (!PlaySources::accepts(root, root / name)) return fail("Missing Play source type");
    for (auto name : {"src/../assets/scenes.json", "assets/scenes/Church.json", "editor/ui.lua",
                      "src/notes.json", "build/Game.hpp", "assets/ui/Language.ru.json", "src/Game.png"})
        if (PlaySources::accepts(root, root / name)) return fail("Unsafe Play source type");

    ScriptInspector script;
    const auto cpp = root / "Move.cpp", lua = root / "Actor.lua", scene = root / "scene.json";
    for (const auto& path : {cpp, lua, scene})
        if (auto status = writeDocumentFile(path, "old"); !status) return status;
    script.browse(scene);
    script.replaceAll("unsaved");
    script.hide();
    script.limitWrites([](const auto& path) { return path.extension() != ".json"; });
    script.browse(scene);
    if (script.active) return fail("Play exposed the hidden scene draft");
    std::vector<std::filesystem::path> saved;
    script.onSaved([&](const auto& path) { saved.push_back(path); });
    script.browse(lua);
    script.replaceAll("return 42");
    script.browse(cpp);
    script.replaceAll("int value;");
    auto save = [&] { script.input({{Key::S, KeyModifier::Control}, {}}); };
    save();
    if (saved.size() != 1 || saved.front() != cpp || readDocumentFile(cpp) != "int value;" ||
        readDocumentFile(lua) != "old" || !script.saveAll() || saved.size() != 2 || saved.back() != lua ||
        readDocumentFile(lua) != "return 42" || readDocumentFile(scene) != "old" || !script.modified(scene))
        return fail("Play save scope or successful write notifications failed");
    script.replaceAll("int newValue;");
    if (auto status = writeDocumentFile(cpp, "external"); !status) return status;
    save();
    if (!script.dirty() || saved.size() != 2 || readDocumentFile(cpp) != "external")
        return fail("Conflicting Play source write was published");
    return {};
}
}
