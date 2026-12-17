#include <Alpha/Engine/PortableLua.hpp>
#include <Alpha/Engine/FixedArchive.hpp>
#if defined(ALPHA_PS1)
#include <psxgpu.h>
#else
#include <cstdio>
#endif

using namespace Alpha::Engine;

alignas(16) static unsigned char storage[65536];

int check() {
    PortableLua script;
    Transform transform{};
    constexpr char source[] = R"(
        local tr = self:getComponent("Transform")
        assert(self.getComponent("Other") == nil, "Unknown component")
        assert(self.state == state, "State")
        assert(type(tr.position.x) == "number", "Type")
        assert(io == nil and os == nil and package == nil and debug == nil, "Packages")
        assert(4 ^ 0.5 == 2 and (-2)^3 == -8 and -2 % 3 == 1, "Operators")
        assert(("abc"..123.5) == "abc123.5", "Concat")
        assert(math.sin(math.pi / 2) > 0.99, "Sine "..math.sin(math.pi / 2))
        function Awake() self.setPosition(1, 2, 3) end
        function OnEnable() tr.position.z = 5 end
        function Start() state.t = 0 end
        function Update(dt)
            state.t = state.t + dt
            tr.position.x = tr.position.x + 5e-1
            local x, y, z = self.position()
            tr.setRotation(x, y, z)
            self.setScale(1, state.t, 1)
        end
        function OnDisable() tr.rotation.z = 9 end
        function OnDestroy() tr.rotation.y = 8 end
    )";
    auto result = script.open(storage, sizeof(storage), source, sizeof(source) - 1, transform);
    if (!result) {
#if !defined(ALPHA_PS1)
        std::fprintf(stderr, "%s\n", result.error().c_str());
#endif
        return 1;
    }
    if (transform.position.x != 1 || transform.position.z != 5) return 2;
    for (int i = 0; i < 60; ++i) if (!script.update(.125f)) return 3;
    if (!script.used() || script.used() >= sizeof(storage)) return 4;
    if (transform.position.x != 31 || transform.rotation.z != 5 || transform.scale.y != 7.5f) return 5;
    if (!script.close() || transform.rotation.y != 8 || transform.rotation.z != 9 || script.used()) return 6;
    if (script.update(0)) return 7;
    auto run = [&](const auto& text, unsigned capacity = sizeof(storage)) {
        return script.open(storage, capacity, text, sizeof(text) - 1, transform);
    };
    if (run("function !")) return 8;
    if (run("state.x = {}; for i=1,10000 do state.x[i] = {x=i} end")) return 9;
    if (run("self.setPosition(100, 200, 0); error('bad init')") || transform.position.x != 31) return 10;
    if (!run("function Update(dt) while true do end end") || script.update(1) || !script.close()) return 11;
    if (run("function Start() self.setPosition(1,2) end")) return 12;
    if (run("return 1", 2048) || run("\x1bLua")) return 13;
    if (!run("function Update() self.setPosition(1,2,3) end") || !script.update(0) || !script.close()) return 14;
    unsigned char bytes[1024]{};
    if (script.saveState(bytes, sizeof(bytes)) || script.loadState(bytes, sizeof(bytes))) return 15;
    constexpr char forest[] = R"(
        local root = self.state
        local child = {speed = 1.25, ok = true, label = "a\000b", extra = false}
        root.child = child
        root.name = "seed"
        function Update(dt)
            assert(root == self.state and state == root and child == state.child)
            if dt == 1 then
                child.speed, child.ok, child.label, child.extra = 3, false, "", nil
                root.temp, root.name = 42, nil
            elseif dt == 2 then
                assert(child.speed == 3 and not child.ok and root.temp == 42)
            else
                assert(child.speed == 1.25 and child.ok and child.label == "a\000b")
                assert(child.extra == false and not root.temp and root.name == "seed")
            end
        end
    )";
    if (!run(forest) || script.saveState(bytes, 20)) return 16;
    auto length = script.saveState(bytes, sizeof(bytes));
    if (!length || !script.update(1)) return 17;
    bytes[*length - 1] ^= 1;
    if (script.loadState(bytes, *length) || !script.update(2)) return 18;
    bytes[*length - 1] ^= 1;
    if (script.loadState(bytes, *length - 1) || !script.update(2)) return 19;
    const auto oldTag = bytes[FixedReader::headerSize];
    bytes[FixedReader::headerSize] = 0xff;
    const auto sign = [&] {
        fixed_detail::write(bytes + 12, fixed_detail::checksum(bytes + FixedReader::headerSize,
                                                                *length - FixedReader::headerSize));
    };
    sign();
    if (script.loadState(bytes, *length) || !script.update(2)) return 25;
    bytes[FixedReader::headerSize] = oldTag;
    sign();
    if (!script.loadState(bytes, *length) || !script.update(0) || !script.close()) return 20;
    if (!run(forest) || !script.update(1) || !script.loadState(bytes, *length) ||
        !script.update(0) || !script.close()) return 21;
    if (!run("state.loop = state") || script.saveState(bytes, sizeof(bytes)) || !script.close()) return 22;
    if (!run("state.fn = function() end") || script.saveState(bytes, sizeof(bytes)) || !script.close()) return 23;
    if (!run("state[1] = 1") || script.saveState(bytes, sizeof(bytes)) || !script.close()) return 24;
    if (!run("state.a = {}; state.b = state.a") || script.saveState(bytes, sizeof(bytes)) || !script.close()) return 26;
    if (!run("local a = state; for i=1,8 do a.k = {}; a = a.k end") ||
        script.saveState(bytes, sizeof(bytes)) || !script.close()) return 27;
    return 0;
}

int main() {
    const auto code = check();
#if defined(ALPHA_PS1)
    ResetGraph(0);
    DISPENV display;
    SetDefDispEnv(&display, 0, 0, 320, 240);
    PutDispEnv(&display);
    DRAWENV draw;
    SetDefDrawEnv(&draw, 0, 0, 320, 240);
    draw.isbg = 1;
    setRGB0(&draw, code * 8, code ? 0 : 255, 0);
    PutDrawEnv(&draw);
    DrawSync(0);
    SetDispMask(1);
    for (;;) { VSync(0); PutDrawEnv(&draw); DrawSync(0); }
#else
    return code;
#endif
}
