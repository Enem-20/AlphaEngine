#include "../Check.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <ResourceMemory.hpp>
#include <array>

using namespace Alpha::Engine;

int main(int argc, char** argv) {
    CHECK(argc == 5);
    const std::filesystem::path root = "asset-api-data";
    MUST(writeDocumentFile(root / "hud.palette", "gold"));
    MUST(writeDocumentFile(root / "reader.lua", R"(
        local fixed = assert(ctx.resources().load("hud.palette"))
        local live = assert(Resources.watch("hud.palette"))
        local lookup = live.channel
        local frame = 0

        function Start()
            assert(type(fixed) == "userdata" and fixed.type == "Palette")
            assert(fixed.name == "gold" and fixed.opacity == 0.5 and fixed.hdr == true)
            assert(fixed.edition == 1 and fixed.version == live.version)
            assert(live.secret == nil and live.hidden == nil and live.reset == nil)
            assert(live.raw == nil and live.samples == nil and live.channels == nil)
            assert(not pcall(function() fixed.opacity = 0 end))
            assert(not pcall(function() live.name = "red" end))
            local rgb, names = live.rgb, fixed.names
            assert(#rgb == 3 and rgb[1] == 240 and rgb[3] == 24)
            assert(#names == 3 and names[2] == "green")
            rgb[1], names[2] = 0, "changed"
            assert(live.rgb[1] == 240 and fixed.names[2] == "green")
            assert(live:channel(2) == 192 and fixed:channel("blue") == 24)
            assert(fixed:tag("\0red") == "gold\0red")
            assert(not pcall(lookup, {}, 1))
            assert(not pcall(lookup, live))
            assert(not pcall(lookup, live, true))
            assert(not pcall(lookup, live, 1.5))
            assert(fixed:checked(1) == 240)
            local result, reason = live:checked(4)
            assert(result == nil and reason == "Invalid channel")
            result, reason = live:checked({})
            assert(result == nil and type(reason) == "string")
        end

        function Update()
            frame = frame + 1
            if frame == 2 then
                assert(lookup(live, "green") == 96)
                assert(live.edition == 2 and live.version ~= fixed.version and not live.error)
                assert(lookup(fixed, 2) == 192 and fixed.edition == 1)
                local copy = assert(live:reload())
                assert(copy.edition == 2 and copy:channel("blue") == 12)
            elseif frame == 3 then
                assert(lookup(live, 1) == 120 and type(live.error) == "string")
                assert(fixed:channel(1) == 240 and fixed.name == "gold")
                local missing, reason = Resources.load("hud.palette")
                assert(missing == nil and type(reason) == "string")
                fixed, live = nil, nil
                collectgarbage("collect")
            elseif frame == 4 then
                local fresh = assert(ctx.resources().load("hud.palette"))
                assert(lookup(fresh, "green") == 96)
            end
            ctx.getComponent("Transform").setPosition(frame, 0, 0)
        end
    )"));

    const auto memory = ResourceMemory::dynamic();
    auto runtime = MUST(Runtime::create({.workers = 2, .assetRoot = root, .headless = true,
                                         .resourceMemory = memory}));
    for (int i : {1, 2, 3}) MUST(runtime.loadModule(argv[i]));
    std::array<GameObject*, 4> readers;
    for (auto& reader : readers) {
        reader = MUST(runtime.createObject("reader"));
        MUST(reader->addBehaviour("Lua", "reader.lua"));
    }
    auto tick = [&](int frame) {
        MUST(runtime.tick(0.01f));
        for (const auto* reader : readers) CHECK(reader->transform().position.x == frame);
    };

    tick(1);
    const auto single = memory.stats().allocations;
    MUST(runtime.loadModule(argv[4]));
    tick(2);
    CHECK(memory.stats().allocations == single + 1);
    MUST(runtime.unloadModule("PaletteLoader"));
    tick(3);
    CHECK(memory.stats().allocations == single - 1);
    MUST(runtime.loadModule(argv[4]));
    tick(4);
}
