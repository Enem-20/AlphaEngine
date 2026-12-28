#pragma once

#include "DocumentSession.hpp"
#include "WidgetCompletion.hpp"
#include <thread>

namespace Editor {
inline Status checkCrossSymbols(const std::filesystem::path& root) {
    std::error_code ec;
    for (auto folder : {"src/components", "assets/ui", "assets/shaders", "assets/materials"}) {
        std::filesystem::create_directories(root / folder, ec);
        if (ec) return fail("Cannot prepare symbol fixtures");
    }
    const auto game = root / "src/Game.cpp", script = root / "src/game.lua",
               component = root / "src/components/Health.hpp", hud = root / "assets/ui/hud.ui.json",
               scene = root / "assets/world.json", shader = root / "assets/shaders/glow.slang",
               material = root / "assets/materials/glow.mat";
    const std::string ui = R"({"screen":"hud","type":"Panel","children":[{"type":"Label","text":"Ж🌞","id":"title"}]})";
    if (!writeDocumentFile(hud, ui) ||
        !writeDocumentFile(root / "assets/ui/menu.ui.json", R"({"screen":"menu","type":"Panel","id":"title"})") ||
        !writeDocumentFile(game, "ui.widget(\"hud\", \"title\"); entity.getComponent<Components::Health>();") ||
        !writeDocumentFile(script, "ui:widget('hud#title')\nentity:getComponent('Health')\n-- ui:widget('hud#title')") ||
        !writeDocumentFile(component, "namespace Gameplay::Components { struct Health { static const Health defaults; int hp{defaults.hp}, armor{}; void f() {} }; }") ||
        !writeDocumentFile(scene, R"({"components":[{"type":"Health","fields":[{"name":"hp","value":8}],"readFrom":"hud#title.Health.hp"}],"material":"materials/glow.mat"})") ||
        !writeDocumentFile(material, R"({"shader":"shaders/glow","parameters":{"brightness":1}})") ||
        !writeDocumentFile(shader, "uniform float brightness;\nfloat shade() { return brightness; }"))
        return fail("Cannot write symbol fixtures");
    DocumentSession session;
    CrossSymbols symbols(root);
    auto& doc = session.current();
    auto wait = [&] {
        auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        do {
            symbols.observe(session);
            if (!symbols.busy()) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        } while (std::chrono::steady_clock::now() < until);
        return false;
    };
    auto open = [&](const auto& path) { return session.open(path, false) && wait(); };
    auto links = [&](std::string_view name, const auto& path, std::size_t count) {
        auto hit = symbols.at(doc, doc.text.find(name));
        if (!hit || hit->definition || !symbols.locations(*hit, LspAction::Rename).empty()) return false;
        auto defs = symbols.locations(*hit, LspAction::Definition);
        return defs.size() == 1 && defs[0].path == path &&
               symbols.locations(*hit, LspAction::References).size() == count;
    };
    if (!open(script) || !links("hud", hud, 4) || !links("title", hud, 4) ||
        !links("Health", component, 5) || symbols.at(doc, doc.text.rfind("title")))
        return fail("Wrong Lua symbol, comment or component binding");
    auto title = symbols.at(doc, doc.text.find("title"));
    auto definitions = symbols.locations(*title, LspAction::Definition);
    if (lspOffset(ui, definitions.front().range.start) != ui.find("title"))
        return fail("Widget location does not use UTF-16");
    auto completes = [&](std::string_view source, std::string_view prefix, std::string_view name, bool json) {
        std::string context;
        std::vector<std::string> choices;
        return WidgetCompletion::suggest(source, prefix, !json, json, context, choices, symbols) &&
               std::ranges::contains(choices, name);
    };
    if (!completes("ui:widget('hud#", "ti", "title", false) ||
        !completes("entity:getComponent('", "He", "Health", false) ||
        !completes(R"({"readFrom":"hud#title.Health.)", "ar", "armor", true) ||
        !completes(R"({"shader":"shaders/glow","parameters":{")", "br", "brightness", true))
        return fail("Missing scoped cross-language completion");
    if (!open(scene) || !links("hp", component, 3) || !links("materials/glow", material, 2) || !links("Health", component, 5) ||
        !open(material) || !links("shaders/glow", shader, 2) || !links("brightness", shader, 2) ||
        !open(game) || !links("title", hud, 4) || !links("Health", component, 5))
        return fail("Missing shader, component or screen navigation");
    doc.move(doc.text.find("title"));
    doc.move(doc.cursor + 5, true);
    doc.replace("points");
    symbols.observe(session);
    unsigned kept{};
    symbols.each(doc, 0, doc.text.size(), [&](auto hit) {
        auto text = std::string_view(doc.text).substr(hit.begin, hit.end - hit.begin);
        if (text == "hud" || text == "Health") ++kept;
        else kept += 10;
    });
    if (kept != 2 || !symbols.busy() || symbols.at(doc, doc.text.find("points")))
        return fail("Draft highlighting or stale navigation during debounce");
    if (!open(hud)) return fail("Cannot open symbol definition");
    doc.move(doc.text.find("title"));
    doc.move(doc.cursor + 5, true);
    doc.replace("points");
    if (!open(game) || !links("points", hud, 2))
        return fail("Missing reference to an unsaved widget in another tab");
    if (!writeDocumentFile(component, "namespace Gameplay::Components { struct Shield {}; }"))
        return fail("Cannot update symbol fixture");
    symbols.refresh();
    if (!wait() || symbols.at(doc, doc.text.find("Health")) || !links("points", hud, 2))
        return fail("Refresh kept a missing definition or lost a draft");
    return {};
}
}
