#pragma once

#include "AssetRelinker.hpp"

namespace Editor {
inline Alpha::Engine::Status checkAssetRelinker() {
    using Alpha::Engine::fail;
    using Text = std::string_view;
    AssetRelinker links({
        {"assets/textures/Oak.png", "assets/art/Birch.png"},
        {"assets/materials/tree.mat", "assets/materials/park/tree.mat"},
        {"assets/shaders/leaf.slang", "assets/shaders/park/oak.slang"},
        {"assets/origins/trees/Oak.origin.json", "assets/origins/park/Birch.origin.json"},
        {"assets/scenes/Lake.json", "assets/scenes/forest/Lake.json"},
        {"assets/intro.json", "assets/ui/intro.json"},
        {"assets/music.ogg", "assets/music.ogg"},
        {"assets/ui/styles/Green.style.json", "assets/ui/styles/forest/Pine.style.json"},
        {"assets/ui/book.fnt", "assets/ui/fonts/book.fnt"},
        {"assets/ui/book.png", "assets/ui/fonts/book atlas.png"},
        {"assets/models/tree.obj", "assets/models/park/tree.obj"},
        {"assets/models/tree.mtl", "assets/models/park/oak.mtl"},
        {"assets/models/map.png", "assets/models/park/map.png"},
        {"assets/models/other.png", "assets/models/other.png"},
        {"assets/ui/tests", "assets/ui/other"},
        {"src/ui/Hud.lua", "src/ui/World/Hud.lua"},
        {"src/scripts/lua/Weather.lua", "src/scripts/lua/Sky.lua"},
        {"src/ui/Keep.lua", "src/ui/Keep.lua"}
    });
    auto check = [&](Text source, Text from, Text to) {
        auto result = links.rewrite(source, from);
        return result && *result == to;
    };
    if (!check("assets/materials/tree.mat",
               "{\r\n  \"texture\" : \"textures\\/Oak.png\", \"name\": \"textures/Oak.png\", \"shader\":\"shaders/leaf\"\r\n}",
               "{\r\n  \"texture\" : \"art/Birch.png\", \"name\": \"textures/Oak.png\", \"shader\":\"shaders/park/oak\"\r\n}") ||
        !check("assets/scenes.json", R"({"scenes":["scenes/Lake.json"]})", R"({"scenes":["scenes/forest/Lake.json"]})") ||
        !check("assets/scenes/Lake.json",
               R"({"origin":"trees/Oak.origin.json","material":"materials/tree.mat","type":"Lua/Weather.lua","fields":[{"name":"texture","value":"textures/Oak.png"},{"name":"caption","value":"textures/Oak.png"}]})",
               R"({"origin":"park/Birch.origin.json","material":"materials/park/tree.mat","type":"Lua/Sky.lua","fields":[{"name":"texture","value":"art/Birch.png"},{"name":"caption","value":"textures/Oak.png"}]})") ||
        !check("assets/ui/Menu.ui.json",
               R"({"$style":"ui/styles/Green.style.json","text":"textures/Oak.png","theme":"Green_Summer","sprite":"textures/Oak.png.bak"})",
               R"({"$style":"ui/styles/forest/Pine.style.json","text":"textures/Oak.png","theme":"Green_Summer","sprite":"textures/Oak.png.bak"})"))
        return fail("Relinking JSON changed formatting, display strings or component references");
    if (!check("src/ui/Hud.lua",
               "--[=[ 'textures/Oak.png' ]=]\nlocal p = './Keep.lua' -- 'textures/Oak.png'\nreturn { label='textures/Oak.png', sprite='textures/Oak.png', type='UI/Hud.lua' }",
               "--[=[ 'textures/Oak.png' ]=]\nlocal p = '../Keep.lua' -- 'textures/Oak.png'\nreturn { label='textures/Oak.png', sprite='art/Birch.png', type='UI/World/Hud.lua' }") ||
        !check("src/view/Screen.hpp",
               "#embed \"../../assets/ui/book.fnt\"\n/* \"textures/Oak.png\" */ return \"shaders/leaf.ashader\"; // \"textures/Oak.png\"",
               "#embed \"../../assets/ui/fonts/book.fnt\"\n/* \"textures/Oak.png\" */ return \"shaders/park/oak.ashader\"; // \"textures/Oak.png\"") ||
        !check("CMakeLists.txt",
               "set(key \"${CMAKE_CURRENT_SOURCE_DIR}/assets/textures/Oak.png\" assets/ui/tests/a.lua) # assets/ui/tests/a.lua",
               "set(key \"${CMAKE_CURRENT_SOURCE_DIR}/assets/art/Birch.png\" assets/ui/other/a.lua) # assets/ui/tests/a.lua"))
        return fail("Relinking scripts or CMake lost source-relative paths or changed comments");
    if (!check("assets/ui/book.fnt", "info face=\"book.png\"\npage id=0 file=\"book.png\"\n",
               "info face=\"book.png\"\npage id=0 file=\"book atlas.png\"\n") ||
        !check("assets/models/tree.obj", " mtllib  tree.mtl  # tree.mtl\r\n", " mtllib  oak.mtl  # tree.mtl\r\n") ||
        !check("assets/models/tree.mtl", "map_Kd -s 1 1 1 map.png", "map_Kd -s 1 1 1 map.png") ||
        !check("assets/models/static.mtl", "map_Kd -clamp on map.png", "map_Kd -clamp on park/map.png"))
        return fail("Relinking font or model references lost adjacent assets");
    if (links.rewriteReference("assets/scenes/Lake.json", "trees/Oak.origin.json") != "park/Birch.origin.json" ||
        links.rewriteReference("assets/scenes/Lake.json", "UI/Hud.lua") != "UI/World/Hud.lua" ||
        links.rewriteReference("src/ui/Keep.lua", "Weather.lua") != "Sky.lua" ||
        AssetRelinker::supported("asset-guids.json") || links.rewrite("assets/models/tree.mtl", "map_Kd other.png"))
        return fail("Unsafe asset relocation or stale scene reference");
    if (!check("assets/scenes/Lake.json",
               R"({"originOverrides": ["removed:UI/Hud.lua", "material:Lua/Weather.lua","field:UI\/Hud.lua:tint:alpha","color","field:Other:UI/Hud.lua","other:UI/Hud.lua"]})",
               R"({"originOverrides": ["removed:UI/World/Hud.lua", "material:Lua/Sky.lua","field:UI/World/Hud.lua:tint:alpha","color","field:Other:UI/Hud.lua","other:UI/Hud.lua"]})") ||
        links.rewriteReference("assets/scenes.json", "field:Lua/Weather.lua:wind") != "field:Lua/Sky.lua:wind" ||
        links.rewriteReference("assets/scenes.json", "removed:UI/Hud.lua") != "removed:UI/World/Hud.lua" ||
        links.rewriteReference("assets/scenes.json", "material:Lua/Weather.lua") != "material:Lua/Sky.lua")
        return fail("Serialized and in-memory Origin overrides disagree");
    auto unchanged = links.rewriteChanged("assets/intro.json", R"({"source":"music.ogg"})");
    auto large = links.rewriteChanged("assets/models/tree.obj", "v 0 1 0\nf 1 2 3\n");
    if (!unchanged || *unchanged || !large || *large || !AssetRelinker::isLabel("caption") ||
        !check("assets/intro.json", R"({"source":"./music.ogg"})", R"({"source":"../music.ogg"})") ||
        !check("cmake/BuildGame.cmake",
               R"(set(SRC "${CMAKE_CURRENT_SOURCE_DIR}/assets/textures/Oak.png" "${CMAKE_CURRENT_LIST_DIR}/../assets/textures/Oak.png"))",
               R"(set(SRC "${CMAKE_CURRENT_SOURCE_DIR}/assets/art/Birch.png" "${CMAKE_CURRENT_LIST_DIR}/../assets/art/Birch.png"))"))
        return fail("Changed a stable asset path or missed a CMake source directory");
    AssetRelinker ambiguous({{"assets/a.png", "assets/b.png"}, {"assets/ui/a.png", "assets/ui/c.png"}});
    auto status = ambiguous.rewrite("assets/ui/menu.json", R"({"sprite":"a.png"})");
    if (status || !status.error().contains("assets/ui/menu.json")) return fail("Ambiguous asset reference accepted");
    constexpr Text table = R"(set(dataRoot "${CMAKE_CURRENT_SOURCE_DIR}/assets")
set(table "${dataRoot}/texts/menu.${lang}.json")
set(start "${dataRoot}/ui/start.json"))";
    constexpr Text print = R"(sprintf(path, "materials/bird-%u.mat", index);)";
    AssetRelinker group({{"assets/texts", "assets/words"},
                         {"assets/texts/menu.en.json", "assets/words/menu.en.json"},
                         {"assets/texts/menu.fr.json", "assets/words/menu.fr.json"},
                         {"assets/ui/start.json", "assets/ui/home.json"},
                         {"assets/materials", "assets/materials/park"}});
    if (group.rewrite("cmake/Tables.cmake", table) != R"(set(dataRoot "${CMAKE_CURRENT_SOURCE_DIR}/assets")
set(table "${dataRoot}/words/menu.${lang}.json")
set(start "${dataRoot}/ui/home.json"))" ||
        group.rewrite("src/Birds.cpp", print) != R"(sprintf(path, "materials/park/bird-%u.mat", index);)")
        return fail("Could not relocate a set of templated paths");
    AssetRelinker partial({{"assets/texts/menu.fr.json", "assets/words/menu.fr.json"},
                           {"assets/texts/menu.en.json", "assets/texts/menu.en.json"},
                           {"assets/materials/bird-2.mat", "assets/materials/owl-2.mat"}});
    auto blocked = partial.rewrite("cmake/Tables.cmake", table);
    if (blocked || !blocked.error().contains("menu.${lang}.json") || partial.rewrite("src/Birds.cpp", print))
        return fail("Partial relocation broke a templated path");
    return {};
}
}
