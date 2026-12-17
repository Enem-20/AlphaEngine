#include "Check.hpp"
#include <Alpha/Engine/UILayout.hpp>

using namespace Alpha::Engine;
using namespace Alpha::Engine::UI;

int main() {
    auto document = MUST(decodeDocument(R"({
        "type":"Column", "anchor":"topRight", "x":-20, "y":10, "width":280, "gap":8, "padding":12,
        "referenceWidth":1280, "referenceHeight":720, "order":-2, "window":3, "background":"#314058cc",
        "children":[
            {"type":"Text", "text":"Пауза"},
            {"type":"Text", "text":"Звук: {volume:percent}", "align":"left", "color":"#a0b0c0"},
            {"type":"Slider", "value":"{volume}", "min":-10, "max":10, "step":5, "id":"gain"},
            {"type":"Button", "text":"{caption}", "fontSize":24, "normal":"#123456", "onClick":"resume"},
            {"type":"ProgressBar", "id":"hp", "min":20, "max":100, "value":80, "fill":"#cc3501"},
            {"type":"Image", "texture":"ui/icon.png", "height":40, "script":"hud.lua"},
            {"type":"Slider", "id":"literal", "min":10, "max":30, "value":20, "interactable":false}
        ]
    })", "json"));
    auto layout = MUST(parseLayout(document));
    CHECK(layout.links.size() == 4);
    CHECK(layout.links[0].text == "Звук: {volume:percent}");
    CHECK(layout.links[1].id == "gain" && layout.links[1].value == "volume");
    CHECK(layout.links[1].min == -10 && layout.links[1].max == 10);
    CHECK(layout.links[2].id == "resume" && layout.links[2].onClick == "resume" && layout.links[2].text == "{caption}");
    CHECK(layout.links[3].script == "hud.lua" && !layout.links[3].id.empty());
    auto game = MUST(Runtime::create({.workers=1, .headless=true}));
    auto view = MUST(layout.panel.build(game));
    CHECK(view.get<Canvas>()->window == 3 && view.get<Canvas>()->order == -2);
    CHECK(view.get<Canvas>()->referenceHeight == 720 && view.get<Canvas>()->referenceWidth == 1280);
    CHECK(view.get<RectTransform>()->x == -20 && view.get<RectTransform>()->anchorX == 1);
    CHECK(view.get<Image>()->color == 0x314058cc);
    auto* label = view.get<Text>(layout.links[0].id);
    CHECK(label && label->color == 0xa0b0c0ff && label->align == "left");
    CHECK(view.get<Slider>("gain")->step == .25f);
    CHECK(view.get<Text>("resume")->size == 24 && view.get<Button>("resume")->normal == 0x123456ff);
    CHECK(view.get<ProgressBar>("hp")->value == .75f && view.get<ProgressBar>("hp")->fill == 0xcc3501ff);
    CHECK(view.get<Image>(layout.links[3].id)->texture == "ui/icon.png");
    CHECK(view.get<Slider>("literal")->value == .5f && !view.get<Slider>("literal")->interactable);
    MUST(view.destroy());
    auto binary = MUST(encodeDocument(document, "cbor"));
    auto reloaded = MUST(parseLayout(MUST(decodeDocument(binary, "cbor"))));
    CHECK(reloaded.links.size() == layout.links.size() && reloaded.links[1].value == "volume");

    for (auto source : {
        R"([])", R"({})", R"({"type":"Column","children":{}})",
        R"({"type":"Column","children":[],"anchor":"wrong"})",
        R"({"type":"Column","children":[],"referenceWidth":480})",
        R"({"type":"Column","children":[],"padding":32,"width":64})",
        R"({"type":"Column","children":[],"window":-1})",
        R"({"type":"Column","children":[],"space":4})"
    }) CHECK_ERROR(parseLayout(MUST(decodeDocument(source, "json"))));
    for (auto control : {
        R"({"type":"Button"})", R"({"type":"Wrong"})", R"({"type":"Text","text":23})",
        R"({"type":"Text","text":"Hi","onClick":"ok"})", R"({"type":"Button","text":"Hi","color":"#xx8899"})",
        R"({"type":"Text","text":"","fontSize":0})", R"({"type":"Slider","height":0})",
        R"({"type":"Slider","value":"{x}bad"})", R"({"type":"Slider","value":"{}"})",
        R"({"type":"Slider","min":1,"max":1})", R"({"type":"Slider","step":0})",
        R"({"type":"Image","script":"../untrusted.lua"})", R"({"type":"Image","texture":"/bad.png"})",
        R"({"type":"ProgressBar","value":1.5})", R"({"type":"Slider","interactable":1})",
        R"({"type":"Slider","id":"volume"},{"type":"Image","id":"volume"})"
    }) {
        auto source = std::string(R"({"type":"Column","children":[)") + control + "]}";
        auto result = parseLayout(MUST(decodeDocument(source, "json")));
        CHECK(!result && result.error().contains("children["));
    }
}
