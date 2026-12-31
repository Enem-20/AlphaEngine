#pragma once

#include <Alpha/Engine/GameLua.hpp>
#include <Alpha/Engine/LuaUI.hpp>
#include <Alpha/Engine/Runtime.hpp>

namespace Alpha::Engine::Android {

inline Status checkLuaWidgets() {
    UI::GameCanvas canvas;
    UI::LuaScreen screen(canvas);
    auto opened = screen.open(R"(
        ui:mount(Canvas{screen="menu", Label{id="caption",text="ready"}, Slider{id="volume",value=0.25}})
        function Update(dt)
            local slider = ui:widget("volume"):getComponent("Slider")
            slider.value = slider.value + dt
        end
    )");
    if (!opened) return opened;
    if (auto status = screen.update(.125f); !status) return status;
    auto* widget = screen.find("volume");
    auto* slider = widget ? widget->getComponent<UI::Slider>() : nullptr;
    if (!slider || slider->value != .375f) return fail("Lua did not update the slider");
    if (auto status = screen.close(); !status) return status;
    if (canvas.size()) return fail("Lua widgets survived screen shutdown");
    return {};
}

// This also runs in packaged projects with no authored behaviour scripts.
inline Status checkLua(Runtime& runtime) {
    static_assert(GameLua::available());
    constexpr char source[] = R"(
        assert(io == nil and os == nil and package == nil and debug == nil)
        local tr = self:getComponent("Transform")
        function Awake() self.setPosition(1, 2, 3) end
        function Start() state.ticks = 0 end
        function Update(dt)
            tr.position.x = tr.position.x + dt * 8
            state.ticks = state.ticks + 1
        end
        function Score(n) return state.ticks * n end
        function OnDestroy() tr.position.y = 7 end
    )";
    if (auto status = PortableLua::checkSyntax(source, sizeof(source) - 1); !status) return status;
    if (PortableLua::checkSyntax("function !", 10) || PortableLua::checkSyntax("\x1bLua", 4))
        return fail("Lua syntax validation accepted invalid input");
    auto created = runtime.createObject("LuaCheck");
    if (!created) return fail(created.error());
    auto& transform = (*created)->transform();
    auto run = [&]() -> Status {
        GameLua vm;
        if (auto status = vm.open(source, sizeof(source) - 1, transform); !status) return status;
        if (auto status = vm.update(.25f); !status) return status;
        if (transform.position.x != 3 || !vm.used() || vm.used() > vm.capacity())
            return fail("Unexpected Lua transform or memory usage");
        GameLua::State<256> checkpoint;
        if (auto status = vm.saveState(checkpoint); !status) return status;
        if (auto status = vm.update(.25f); !status) return status;
        if (auto status = vm.loadState(checkpoint); !status) return status;
        constexpr float multiplier = 5;
        auto score = vm.invoke("Score", &multiplier, 1);
        if (!score) return fail(score.error());
        if (*score != 5 || transform.position.x != 5) return fail("Lua checkpoint did not restore state");
        if (auto status = vm.close(); !status) return status;
        if (transform.position.y != 7 || vm.used()) return fail("Lua shutdown failed");
        if (vm.open("while true do end", transform)) return fail("Lua instruction limit failed");
        return {};
    };
    auto status = run();
    auto removed = runtime.destroyObject((*created)->id());
    if (!status) return status;
    if (!removed) return removed;
    return checkLuaWidgets();
}

}
