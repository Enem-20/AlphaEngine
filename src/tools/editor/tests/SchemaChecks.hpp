#pragma once
#include "SchemaCatalog.hpp"
#include "PlayApi.hpp"
#include <Alpha/Engine/SaveFile.hpp>
#include <Alpha/Json/Json.hpp>
#include <algorithm>

namespace Editor {
inline Alpha::Engine::Status checkSchemas(const std::filesystem::path& dir) {
    namespace fs = std::filesystem;
    using Alpha::Engine::fail;
    using Alpha::Engine::readDocumentFile;
    using View = std::string_view;
    std::error_code ec;
    fs::create_directories(dir, ec);
    auto root = fs::canonical(dir, ec);
    if (ec) return fail("Cannot prepare schema checks");
    SchemaCatalog catalog(root);
    ComponentSource player;
    player.value.type = "Player";
    player.value.fields = {{"health", 2}, {"mode", 2}, {"flag", 1}, {"label", 0, "name"}, {"side", 0}};
    player.numbers = {{"health", 0, 100, true}};
    player.choices = {{"mode", "Idle", 2}, {"mode", "Walk", 4}, {"flag", "Off", 0}, {"flag", "On", 1},
                      {"side", "Left", 0}, {"side", "Right", 1}};
    auto revision = catalog.revision();
    catalog.bind({&player, 1});
    if (revision == catalog.revision()) return fail("Schema catalog revision did not change");
    const auto scene = root / "assets/scenes/sub/player.json", origin = root / "assets/origins/player.origin.json";
    const auto ui = root / "assets/ui/example.ui.json";
    std::string detail;
    auto valid = [&](const fs::path& file, View source, View error = {}) {
        auto parsed = Alpha::Json::Codec{}.parse(source);
        if (!parsed) return false;
        auto issue = catalog.validate(file, source, *parsed);
        detail = issue ? issue->message + " at " + std::to_string(issue->offset) : "Missing issue for " + std::string(error);
        if (error.empty()) return !issue;
        return issue && !issue->message.empty() && issue->offset == source.find(error);
    };
    if (!valid(ui, R"({"type":"Column","children":[{"type":"Text","fontSize":20,"text":"Hi"},{"type":"Button","onClick":"next"},{"type":"Slider","value":"{height}"}]})") ||
        !valid(ui, R"({"$theme":"x","dialogue":{"$style":"menu","color":"#ffeeddff"}})") ||
        !valid(ui, R"({"type":"Column","children":[{"type":"Button","normal":"bad"}]})", R"("bad")") ||
        !valid(ui, R"({"type":"Slider","interactable":42})", "42") ||
        !valid(root / "src/ui/a.json", R"({"type":"Button","normal":4294967296})", "4294967296") ||
        !valid(root / "settings.json", R"({"type":"Other","children":0})"))
        return fail("Widget schema validation failed: " + detail);
    if (!valid(ui, R"({"$style":"ui/styles/hud.style.json","$pixelScale":2,"hud":{"role":"Body","anchorMin":[0,1],"compact":[1,2,3,4]},"button":{"parent":"hud","sprite":"ui/icon.png","vertical":512,"visible":false}})") ||
        !valid(ui, R"({"$style":{"name":"Local","roles":{}},"a":{"type":"Group","padding":5},"b":{"type":"Separator","vertical":true},"c":{"type":"Grid","columns":2,"gap":4},"d":{"padding":[0,1,2,3]}})") ||
        !valid(ui, R"({"hud":{"anchorMin":[0,2]}})", "[0,2]") ||
        !valid(ui, R"({"a":{"anchorMin":[1,0],"anchorMax":[0,1]}})", "[1,0]") ||
        !valid(ui, R"({"a":{"position":[0]}})", "[0]") ||
        !valid(ui, R"({"a":{"type":"Grid","columns":2.5}})", "2.5") ||
        !valid(ui, R"({"a":{"color":"#ff0000"}})", R"("#ff0000")") ||
        !valid(ui, R"({"a":{"parent":"missing"}})", R"("missing")") ||
        !valid(ui, R"({"a":{"type":"Separator","vertical":256}})", "256") ||
        !valid(ui, R"({"$pixelScale":0,"a":{}})", "0") ||
        !valid(ui, R"({"a":{"minFontSize":28,"fontSize":20}})", "28"))
        return fail("Named panel schema validation failed");
    auto check = [&](View name, View value, bool ok = false) {
        auto text = std::string(R"({"objects":[{"components":[{"fields":[{"name":")") + std::string(name) +
                    R"(","value":)" + std::string(value) + R"(}],"type":"Player"}]}]})";
        return valid(scene, text, ok ? View{} : value) && valid(origin, text, ok ? View{} : value);
    };
    if (!check("mode", "4", true) || !check("mode", "3") || !check("flag", "false", true) ||
        !check("flag", "2") || !check("side", "true") || !check("health", "5.5") || !check("health", "101") ||
        !check("label", "7") || !check("label", R"("abc")", true))
        return fail("Component schema validation failed");
    std::vector<std::string> matches;
    auto offers = [&](const fs::path& file, View before, View prefix, View item, View suffix = {}) {
        matches.clear();
        return catalog.complete(file, before, prefix, matches, suffix) &&
               std::ranges::contains(matches, item) && !catalog.hint(file, before, item, suffix).empty();
    };
    constexpr View before = R"({"objects":[{"components":[{"fields":[{"name":")";
    constexpr View after = R"(","value":2}],"type":"Player"}]}]})";
    if (!offers(scene, before, "he", "health", after) ||
        !offers(ui, R"({"$)", "st", "style") ||
        !offers(ui, R"({"hud":{")", "anch", "anchorMin") ||
        !offers(ui, R"({"hud":{"visible":)", "fa", "false") ||
        !offers(ui, R"({"hud":{"type":")", "Gr", "Grid") ||
        !offers(ui, R"({"hud":{")", "minC", "minCellWidth", R"(","type":"Grid"}})") ||
        catalog.hint(ui, R"({"hud":{")", "anchorMin") != "WidgetSpec.anchorMin  float[2]" ||
        catalog.complete(ui, R"({"hud":{"parent":")", "pa", matches) ||
        !offers(origin, R"({"components":[{"type":"Player","fields":[{"name":"mode","value":)", "", "4") ||
        !offers(scene, R"({"components":[{"fields":[]},{"type":")", "Pl", "Player") ||
        !offers(ui, R"({"type":"Slider",")", "ste", "step") ||
        catalog.hint(ui, R"({"type":"Slider",")", "step") != "Slider.step  float" ||
        catalog.complete(ui, R"({"type":"Slider","readFrom":")", "", matches))
        return fail("Schema completion failed");
    auto folder = root / "generated";
    auto sceneFile = folder / "scene.schema.json", originFile = folder / "origin.schema.json";
    if (auto status = catalog.exportTo(folder); !status) return status;
    auto stamp = fs::last_write_time(sceneFile, ec);
    if (ec || !catalog.exportTo(folder) || fs::last_write_time(sceneFile, ec) != stamp || ec)
        return fail("Generated schemas were rewritten");
    auto original = readDocumentFile(sceneFile);
    auto widgets = readDocumentFile(folder / "widgets.schema.json");
    if (!original || !widgets || !Alpha::Json::Codec{}.parse(*original) || !Alpha::Json::Codec{}.parse(*widgets) ||
        !original->contains("Player") || !original->contains("Walk") || !widgets->contains("Slider") ||
        !widgets->contains("WidgetSpec.anchorMin") || !widgets->contains("$pixelScale") || widgets->contains("themedButton"))
        return fail("Schema export is missing reflected metadata");
    catalog.bind({});
    if (offers(scene, before, "he", "health", after) || !catalog.exportTo(folder) ||
        readDocumentFile(sceneFile).value_or("").contains("Player")) return fail("Stale schema after module change");
    auto saved = readDocumentFile(sceneFile);
    auto modified = readDocumentFile(originFile).value_or("") + " ";
    catalog.bind({&player, 1});
    if (!saved || !Alpha::Engine::writeDocumentFile(originFile, modified) ||
        catalog.exportTo(folder) || readDocumentFile(sceneFile) != saved ||
        readDocumentFile(originFile).value_or("") != modified)
        return fail("Schema export overwrote manual changes");
    fs::remove(originFile, ec);
    if (ec || !Alpha::Engine::createDocumentFile(originFile, "{}") || catalog.exportTo(folder) ||
        readDocumentFile(originFile).value_or("") != "{}") return fail("Replaced an unrelated schema");
    fs::remove(originFile, ec);
    if (ec || catalog.exportTo(root / ".." / "other")) return fail("Schema output escaped project");
    auto alias = root / "linked";
    fs::create_directory_symlink(folder, alias, ec);
    if (!ec) {
        if (catalog.exportTo(alias / "unsafe") || fs::exists(folder / "unsafe", ec))
            return fail("Schema export followed a directory link");
        fs::remove(alias, ec);
    }
    fs::create_symlink(sceneFile, originFile, ec);
    if (!ec) {
        if (catalog.exportTo(folder) || readDocumentFile(sceneFile) != saved)
            return fail("Schema export followed a file link");
        fs::remove(originFile, ec);
    }
    return {};
}
}
