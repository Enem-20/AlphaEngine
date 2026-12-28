#include <Alpha/Engine/GameLua.hpp>

using namespace Alpha::Engine;

namespace {
constexpr char source[] = R"(
    local target = self:getComponent("Transform")
    function Awake() self.setPosition(1, 0, 0) end
    function OnEnable() target.position.y = 2 end
    function Start() state.motion = {x = 3} end
    function Update(dt)
        state.motion.x = state.motion.x + dt
        target.position.z = state.motion.x
    end
    function OnDisable() target.rotation.y = 4 end
    function OnDestroy() target.rotation.z = 5 end
    function Scale(x, y) return x * y end
    function Bad() return "5" end
)";
}

int main() {
    static_assert(GameLua::available() || sizeof(GameLua) == 1);
    static_assert(!GameLua::available() || GameLua::capacity() == GameLimits::luaBytes);
    static_assert(!GameLua::available() || (sizeof(GameLua) < GameLimits::luaBytes) == GameLimits::dynamic);
    Transform target{};
    GameLua script;
    const float args[]{2,3};
    if (script.invoke("Scale", args, 2)) return 16;
    GameLua::State<128> checkpoint;
    if (script.active() || script.used() || script.update(0) ||
        script.saveState(checkpoint) || script.loadState(checkpoint)) return 1;
    if constexpr (!GameLua::available()) {
        if (GameLua::capacity() || script.open(source, target) ||
            script.open(source, sizeof(source) - 1, target) || script.close()) return 2;
        if (script.saveState(checkpoint.bytes, sizeof(checkpoint.bytes)) ||
            script.loadState(checkpoint.bytes, 0) || target.position.x != 0) return 3;
        return 0;
    }
    if (script.open(nullptr, target) || script.open("function !", target) || script.active()) return 4;
    if (!script.open(source, target) || !script.active() ||
        !script.used() || script.used() > script.capacity()) return 5;
    if (target.position.x != 1 || target.position.y != 2 || script.open(source, target)) return 6;
    if (script.invoke("Missing",args,2) || script.invoke("Scale",nullptr,2) ||
        script.invoke("Bad",nullptr,0) || script.invoke("Scale",args,2).value_or(0) != 6) return 17;
    if (script.update(-1) || !script.update(.25f) || target.position.z != 3.25f) return 7;
    GameLua::State<4> tiny;
    if (script.saveState(tiny) || !script.saveState(checkpoint) || !checkpoint.size) return 8;
    if (!script.update(1) || target.position.z != 4.25f) return 9;
    auto invalid = checkpoint;
    invalid.size = sizeof(invalid.bytes) + 1;
    if (script.loadState(invalid)) return 10;
    invalid = checkpoint;
    invalid.bytes[0] ^= 1;
    if (script.loadState(invalid) || !script.update(0) || target.position.z != 4.25f) return 11;
    if (!script.loadState(checkpoint) || !script.update(.25f) || target.position.z != 3.5f) return 12;
    if (!script.close() || script.active() || script.used() ||
        target.rotation.y != 4 || target.rotation.z != 5) return 13;
    if (!script.open(source, sizeof(source) - 1, target) ||
        !script.loadState(checkpoint.bytes, checkpoint.size) || !script.update(0) ||
        target.position.z != 3.25f || !script.close()) return 14;
    if (!script.open("function OnDestroy() error('failure') end", target) || script.close() ||
        script.active() || script.used()) return 15;
}
