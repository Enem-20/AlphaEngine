#include "Check.hpp"
#include <Alpha/Engine/HotReload.hpp>
#include <Alpha/Engine/SaveFile.hpp>

using namespace Alpha::Engine;

int main() {
    static_assert(std::is_aggregate_v<HotReloadSettings>);
    HotReloadSettings policy;
    MUST(policy.validate());
    CHECK(policy.moduleEnabled("GameScripts") && policy.resourceEnabled("levels/one.bin"));

    policy.groups = {{"graphics", false}, {"scripts", false}, {"ui", false},
                     {"audio", false}, {"other", false}};
    for (auto name : {"AlphaRenderer", "AlphaMaterial", "AlphaModel", "AlphaTexture",
                      "AlphaLua", "GameScripts", "AlphaUI", "AlphaAudio", "AlphaResources", "Mod"})
        CHECK(!policy.moduleEnabled(name));
    policy.systems = {{"AlphaRenderer", true}, {"Mod", true}, {"AlphaLua", true}};
    CHECK(policy.moduleEnabled("Mod") && !policy.moduleEnabled("ModExtra"));
    CHECK(policy.resourceEnabled("graphics.json") && policy.resourceEnabled("graphics/passes/a.json"));
    CHECK(policy.resourceEnabled("shaders/water.ashader") && policy.resourceEnabled("water.SLANG"));
    CHECK(policy.resourceEnabled("ui/menu.lua") && !policy.moduleEnabled("GameScripts"));
    CHECK(!policy.resourceEnabled("ui/menu.json") && !policy.resourceEnabled("ui/menu.cbor"));
    CHECK(!policy.resourceEnabled("ui/FiraSans.png") && !policy.resourceEnabled("ui/FiraSans.fnt"));
    CHECK(!policy.resourceEnabled("music.wav") && !policy.resourceEnabled("alpha.materials"));
    policy.assets = {{"lua", false}, {"graphics", false}, {"shaders", true}, {"textures", true},
                     {"materials", true}, {"models", true}, {"ui", true}, {"fonts", false},
                     {"audio", true}, {"other", false}};
    for (auto name : {"a.png", "b.bmp", "ui/icon.jpg", "c.JPEG", "test.mat", "alpha.materials",
                      "ship.obj", "levels/ship.FbX", "ui/menu.json", "ui/hud/game.cbor", "audio/pop.wav"})
        CHECK(policy.resourceEnabled(name));
    for (auto name : {"a.lua", "graphics.json", "graphics/post.json", "ui/FiraSans.png",
                      "ui/fonts/menu.png", "ui/menu.fnt", "levels/menu.json", "untyped"})
        CHECK(!policy.resourceEnabled(name));
    policy.files = {{"города/скрипт.lua", true}, {"a.png", false}, {"alpha.materials", false}};
    CHECK(policy.resourceEnabled("города/скрипт.lua"));
    CHECK(!policy.resourceEnabled("a.png") && policy.resourceEnabled("icons/a.png"));
    CHECK(!policy.resourceEnabled("alpha.materials"));
    MUST(policy.validate());
    CHECK(MUST(deserialize<HotReloadSettings>(MUST(serialize(policy)))) == policy);
#if ALPHA_DOCUMENT_FORMATS
    for (const auto* format : {"json", "cbor"})
        CHECK(MUST(deserialize<HotReloadSettings>(MUST(serialize(policy, format)), format)) == policy);
#endif

    policy.modules = false;
    CHECK(!policy.moduleEnabled("AlphaRenderer") && policy.resourceEnabled("a.ashader"));
    policy.modules = true;
    policy.resources = false;
    CHECK(policy.moduleEnabled("AlphaRenderer") && !policy.resourceEnabled("города/скрипт.lua"));
    policy.resources = true;
    policy.enabled = false;
    CHECK(!policy.moduleEnabled("Mod") && !policy.resourceEnabled("города/скрипт.lua"));

    CHECK_ERROR(HotReloadSettings{.groups={{"graphic", true}}}.validate());
    CHECK_ERROR(HotReloadSettings{.assets={{"texture", true}}}.validate());
    CHECK_ERROR(HotReloadSettings{.systems={{"", false}}}.validate());
    CHECK_ERROR(HotReloadSettings{.systems={{"folder/custom", true}}}.validate());
    for (auto path : {"", "/a", ".", "..", "a/../b", "./file", "x//y", "x/", "a/.", "a/..",
                      "D:/a", "D:\\a", "a\\..\\b", "folder/*.png", "x\ny"})
        CHECK_ERROR(HotReloadSettings{.files={{path, true}}}.validate());
    CHECK_ERROR(HotReloadSettings{.files={{std::string("x\0y", 3), true}}}.validate());
}
