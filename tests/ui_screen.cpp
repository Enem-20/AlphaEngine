#include "Check.hpp"
#include <Alpha/Engine/Screen.hpp>

using namespace Alpha::Engine;

#if ALPHA_TEST_STATIC
extern "C" const Module* alphaModule_AlphaResources() noexcept;
#endif

struct MenuState {
    std::string name{"Музыка"};
    float volume = .75f;
    double distance = 15;
    unsigned clicks{};
    void mute() { volume = 0; ++clicks; }
    Status reject() { return fail("cancel"); }
};

int main(int argc, char** argv) {
    const std::filesystem::path root = "ui-screen";
    auto game = MUST(Runtime::create({.workers=2, .assetRoot=root, .headless=true}));
#if ALPHA_TEST_STATIC
    MUST(game.loadBuiltin(alphaModule_AlphaResources));
#else
    CHECK(argc == 2);
    MUST(game.loadModule(argv[1]));
#endif
    const std::string path = "ui/menu.json";
    const auto doc = R"UI({"type":"Column","children":[
        {"type":"Text","id":"label","text":"{name} {volume:percent} ({clicks})"},
        {"type":"Slider","id":"vol","value":"{volume}"},
        {"type":"ProgressBar","id":"bar","value":"{volume}"},
        {"type":"Slider","id":"dist","min":10,"max":20,"value":"{distance}"},
        {"type":"Button","text":"Отключить","onClick":"mute"},
        {"type":"Button","text":"Отмена","onClick":"reject"}]})UI";
    auto set = [&](const std::string& text) {
        MUST(writeDocumentFile(root / path, text));
        MUST(game.invalidateResource(path));
    };
    set(doc);
    auto screen = MUST(UI::load<MenuState>(game, path));
    auto label = [&] { return screen.view().get<UI::Text>("label")->text; };
    auto* vol = screen.view().get<UI::Slider>("vol");
    auto* dist = screen.view().get<UI::Slider>("dist");
    CHECK(label() == "Музыка 75 % (0)" && vol->value == .75f && dist->value == .5f);
    vol->value = .5f;
    dist->value = .75f;
    MUST(screen.update());
    CHECK(screen.model.volume == .5 && screen.model.distance == 17.5);
    CHECK(screen.view().get<UI::ProgressBar>("bar")->value == .5f && label() == "Музыка 50 % (0)");
    screen.model.name.clear();
    screen.model.volume = .25f;
    MUST(screen.update());
    CHECK(label() == " 25 % (0)" && vol->value == .25f);
    auto* mute = screen.view().get<UI::Button>("mute");
    mute->clicked = true;
    MUST(screen.update());
    mute->clicked = false;
    CHECK(screen.model.clicks == 1 && label() == " 0 % (1)" && vol->value == 0);
    auto* reject = screen.view().get<UI::Button>("reject");
    reject->clicked = true;
    CHECK_ERROR(screen.update());
    reject->clicked = false;
    auto id = screen.view().object()->id();
    MUST(screen.show(false));
    for (auto bad : {"{", R"({"type":"Column","children":[{"type":"Text","text":"{missing}"}]})",
                     R"({"type":"Column","children":[{"type":"Slider","value":"{name}"}]})",
                     R"({"type":"Column","children":[{"type":"Button","text":"X","onClick":"typo"}]})"}) {
        set(bad);
        CHECK_ERROR(screen.update());
        CHECK(screen.view().object()->id() == id);
        MUST(screen.update());
    }
    screen.model.volume = .5f;
    set(doc);
    MUST(screen.update());
    CHECK(!game.findObject(id) && !screen.view().get<UI::Canvas>()->visible && label() == " 50 % (1)");
    auto options = MUST(game.currentSettings());
    options.hotReload.groups["ui"] = false;
    MUST(game.applySettings(options));
    MUST(game.tick(0));
    const char* replaced = R"({"type":"Column","children":[{"type":"Text","id":"label","text":"Updated {clicks}"}]})";
    MUST(writeDocumentFile(root / path, replaced));
    MUST(game.invalidateResource("other.txt"));
    MUST(screen.update());
    CHECK(label() == " 50 % (1)");
    options.hotReload.files[path] = true;
    MUST(game.applySettings(options));
    MUST(game.tick(0));
    MUST(screen.update());
    CHECK(label() == "Updated 1");
    MUST(screen.destroy());
    CHECK_ERROR(screen.update());
    set(R"({"type":"Column","children":[{"type":"Text","id":"label","text":"Static"}]})");
    auto plain = MUST(UI::load(game, path));
    MUST(plain.update());
    CHECK(plain.view().get<UI::Text>("label")->text == "Static");
    MUST(plain.destroy());
    MUST(writeDocumentFile(root / "ui/test.cbor", MUST(encodeDocument(MUST(decodeDocument(doc, "json")), "cbor"))));
    auto cbor = MUST(UI::load<MenuState>(game, "ui/test.cbor"));
    CHECK(cbor.view().get<UI::Slider>("vol")->value == .75f);
    MUST(cbor.destroy());

    MUST(registerFormat("screenlayout", makeFormat(Alpha::Json::Codec{})));
    const std::string custom = "ui/settings.ScreenLayout";
    MUST(writeDocumentFile(root / custom, doc));
    MUST(game.invalidateResource(custom));
    auto empty = MUST(game.serializeGame());
    auto menu = MUST(UI::load<MenuState>(game, custom));
    MUST(writeDocumentFile(root / custom, replaced));
    MUST(game.invalidateResource("other.txt"));
    MUST(menu.update());
    CHECK(menu.view().get<UI::Slider>("vol"));
    options.hotReload.files[custom] = true;
    MUST(game.applySettings(options));
    MUST(game.tick(0));
    MUST(menu.update());
    CHECK(menu.view().get<UI::Text>("label")->text == "Updated 0");
    MUST(menu.destroy());
    MUST(unregisterFormat("screenlayout"));

    MUST(game.deserializeGame(empty));
    auto old = MUST(UI::load(game, path));
    auto previous = old.view().object()->id();
    auto copy = old.view();
    MUST(game.deserializeGame(empty));
    auto panel = MUST(UI::Panel().title("New").build(game));
    CHECK(panel.object()->id() == previous);
    CHECK_ERROR(old.update());
    CHECK_ERROR(old.show(false));
    CHECK_ERROR(old.destroy());
    CHECK(!copy.object());
    CHECK_ERROR(copy.destroy());
    CHECK(panel.get<UI::Canvas>()->visible);
    MUST(panel.destroy());
}
