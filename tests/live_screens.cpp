#include "Check.hpp"
#include <Alpha/Engine/LiveScreen.hpp>

using namespace Alpha::Engine;
using namespace Alpha::Engine::UI;

int main() {
    GameCanvas canvas;
    LiveScreen hud{"src/ui.lua"};
    LiveScreen* target[]{&hud};
    auto reload = [&](std::string_view source) { return LiveScreen::reload(canvas, target, source, .01f); };
    auto text = [&]() -> std::string_view {
        auto* title = canvas.widget("hud", "caption");
        CHECK(title && title->getComponent<Label>());
        return title->getComponent<Label>()->text;
    };
    CHECK_ERROR(reload("error('bad first HUD')"));
    CHECK(canvas.size() == 0);
    MUST(hud.open(canvas, R"(
        local count = ui:state(1,"count")
        state.ticks = 0
        state.config = {volume = 4}
        ui:mount(Canvas{screen="hud",Label{id="caption",text=ui:bind(count,function()
            return string.format("%d",count:get()) end)}})
        function Update(dt)
            state.ticks = state.ticks + 1
            count:set(count:get()+1)
        end
    )"));
    MUST(hud.update(.01f));
    CHECK(text() == "2");
    const auto id = canvas.widget("hud", "caption")->id();
    for (auto broken : {"bad lua !", "function Awake() error('bad awake') end",
                        "ui:mount(Canvas{screen='hud'}) function Update(dt) error('bad update') end",
                        "ui:state(false,'count')"}) {
        CHECK_ERROR(reload(broken));
        CHECK(canvas.size() == 2 && canvas.widget("hud", "caption")->id() == id && text() == "2");
    }
    MUST(hud.update(.01f));
    CHECK(text() == "3");
    CHECK(MUST(reload(R"(
        local extra = ui:state(false)
        local enabled = ui:state(false,"enabled")
        local count = ui:state(10,"count")
        state.ticks = 0
        state.config = {volume = 0, speed = 8}
        local config = state.config
        function Awake() state.newField = 7 end
        ui:mount(Canvas{screen="hud",Label{id="caption",text=ui:bind(count,function()
            return string.format("new %d",count:get()) end)}})
        function Start() count:set(0) end
        function Update(dt)
            assert(state.ticks == 2 and not extra:get())
            assert(config == state.config and config.volume == 4 and config.speed == 8)
            assert(state.newField == 7 and not enabled:get())
            assert(count:get() == 3)
            count:set(count:get()+10)
        end
    )")) == 1);
    MUST(hud.update(.01f));
    CHECK(text() == "new 13" && canvas.size() == 2);
    MUST(reload(R"(
        local enabled = ui:state(true,"enabled")
        assert(not enabled:get() and state.newField == 7 and state.config.speed == 8)
        ui:mount(Canvas{screen="hud",Label{id="caption",text="restored"}})
    )"));
    CHECK(text() == "restored");
    LiveScreen panel{"src/ui/test.json"};
    LiveScreen* panels[]{&panel};
    const auto layout = R"({"type":"Canvas","screen":"menu","children":[{"type":"Slider","id":"vol","value":0.25}]})";
    MUST(panel.open(canvas, layout));
    auto slider = [&] { return canvas.widget("menu", "vol")->getComponent<Slider>(); };
    slider()->value = .75f;
    CHECK_ERROR(LiveScreen::reload(canvas, panels, "{", .01f));
    CHECK(slider()->value == .75f);
    MUST(LiveScreen::reload(canvas, panels, layout, .01f));
    CHECK(slider()->value == .75f && canvas.size() == 4);
    LiveScreen a{"src/ui/shared.lua"}, b{"src/ui/shared.lua"};
    LiveScreen* pair[]{&a, &b};
    MUST(a.open(canvas, "state.fail = false ui:mount(Canvas{screen='a'})"));
    MUST(b.open(canvas, "state.fail = true ui:mount(Canvas{screen='b'})"));
    CHECK_ERROR(LiveScreen::reload(canvas, pair, "ui:mount(Canvas{}) function Update() assert(not state.fail) end", .01f));
    CHECK(canvas.size() == 6 && canvas.widget("a") && canvas.widget("b"));
}
