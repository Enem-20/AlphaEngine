#include "Check.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <array>

using namespace Alpha::Engine;

#if ALPHA_DOCUMENT_FORMATS && defined(ALPHA_TEST_PLAYBACK)
static void audioSettings(const std::filesystem::path& root, char** argv) {
    const auto file = root / "mixer.cbor";
    MUST(saveSettings(file, GameSettings{}));
    MUST(writeDocumentFile(root / "mixer.lua", R"(
        local frame = 0
        function Update()
            frame = frame + 1
            local s = engine.settings()
            if frame == 1 then
                assert(s.audio.volume == 1 and s.audio == s.game.audio)
                assert(not s.setNumber("audio", 0.5))
                s.audio.volume, s.graphics.maxFps = 0.75, 157
                assert(s.apply())
                assert(s.save())

                local bad = engine.settings()
                bad.graphics.maxFps = 30
                for _, value in ipairs({-0.25, 1.5, "loud"}) do
                    bad.audio.volume = value
                    local ok, reason = bad.apply()
                    assert(not ok and reason:find("audio", 1, true))
                end
                bad.audio.volume, bad.audio.volum = 0.5, 0.25
                local ok, reason = bad.apply()
                assert(not ok and reason:find("audio", 1, true))
                assert(s.maxFps() == 0)
            elseif frame == 2 then
                assert(s.audio.volume == 0.75 and s.graphics.maxFps == 157)
                assert(engine.Audio.play("tone.wav"))
                s.audio.volume, s.graphics.maxFps = 0.25, 90
                assert(s.apply())
            elseif frame == 3 then
                assert(s.audio.volume == 0.25 and s.graphics.maxFps == 90)
                assert(s.reload())
            elseif frame == 4 then
                assert(s.audio.volume == 0.75 and s.graphics.maxFps == 157)
                s.audio.volume, s.graphics.maxFps = 0, 60
                assert(s.apply())
                assert(s.save())
                error("discard mixer edit")
            end
        end
    )"));
    auto runtime = MUST(Runtime::create({.workers = 2, .assetRoot = root, .headless = false,
                                         .settingsFile = file, .watchSettings = false}));
    for (int i : {1, 2, 4}) MUST(runtime.loadModule(argv[i]));
    auto* player = MUST(runtime.createObject("mixer"));
    MUST(player->addBehaviour("Lua", "mixer.lua"));
    auto checkSaved = [](const GameSettings& settings) {
        struct Mixer { double volume; };
        CHECK(MUST(settings.get<Mixer>("audio")).volume == 0.75);
        CHECK(settings.graphics.maxFps == 157);
    };
    MUST(runtime.tick(0.01f));
    checkSaved(MUST(loadSettings(file)));
    MUST(runtime.tick(0.01f));
    MUST(runtime.tick(0.01f));
    const auto rejected = runtime.tick(0.01f);
    CHECK(!rejected && rejected.error().find("discard mixer edit") != std::string::npos);
    checkSaved(MUST(runtime.currentSettings()));
    MUST(runtime.tick(0.01f));
    checkSaved(MUST(runtime.currentSettings()));
    checkSaved(MUST(loadSettings(file)));
}
#endif

int main(int argc, char** argv) {
    CHECK(argc == 6);
    const std::filesystem::path root = "lua-resource-data";

    std::string bmp(62, '\0');
    bmp[0] = 'B'; bmp[1] = 'M'; bmp[2] = 62;
    bmp[10] = 54; bmp[14] = 40; bmp[18] = 2; bmp[22] = 1;
    bmp[26] = 1; bmp[28] = 24; bmp[34] = 8;
    bmp[56] = bmp[58] = '\xff';
    MUST(writeDocumentFile(root / "colors.bmp", bmp));
    constexpr char wav[] = "RIFF\x28\0\0\0WAVEfmt \x10\0\0\0\x01\0\x02\0"
                           "\x40\x1f\0\0\x80\x3e\0\0\x02\0\x08\0data\x04\0\0\0\0\x80\xc0\x40";
    MUST(writeDocumentFile(root / "tone.wav", {wav, sizeof(wav) - 1}));
#if ALPHA_DOCUMENT_FORMATS && defined(ALPHA_TEST_PLAYBACK)
    audioSettings(root, argv);
#endif
    MUST(writeDocumentFile(root / "triangle.obj",
        "v 0 0 0\nv 1 0 0\nv 0 1 0\nvn 0 0 1\nvt 0 0\nvt 1 0\nvt 0 1\n"
        "f 1/1/1 2/2/1 3/3/1\n"));
    MUST(writeDocumentFile(root / "assets.lua", R"(
        local image = assert(Resources.load("colors.bmp"))
        local live = assert(Resources.watch("colors.bmp"))
        local pixel = live.pixel
        local clip = assert(Resources.load("tone.wav"))
        local audio = assert(Resources.watch("tone.wav"))
        local model = assert(Resources.load("triangle.obj"))
        local frame, replacement = 0

        function Start()
            assert(image.type == "Texture" and image.path == "colors.bmp")
            assert(image.width == 2 and image.height == 1 and image.version > 0)
            assert(image.sample == nil and image.vertex == nil and image.index == nil)
            assert(clip.pixel == nil and clip.vertex == nil and clip.index == nil)
            assert(model.pixel == nil and model.sample == nil)
            assert(image.pixel == live.pixel and image.reload == model.reload)
            assert(live.error == nil and live.version == image.version)
            assert(not pcall(function() live.width = 3 end))
            local r,g,b,a = image:pixel(2,1)
            assert(r == 0 and g == 255 and b == 0 and a == 255)
            assert(not pcall(function() image.width = 3 end))
            assert(not pcall(image.pixel, image, 0, 1))
            assert(not pcall(image.pixel, image, 1.5, 1))
            assert(not pcall(image.pixel, clip, 1, 1))
            assert(clip.type == "AudioClip" and clip.sampleRate == 8000)
            assert(clip.channels == 2 and clip.frames == 2)
            assert(clip:sample(1,1) == -1 and clip:sample(1,2) == 0)
            assert(clip:sample(2,1) == 0.5 and clip:sample(2,2) == -0.5)
            assert(not pcall(clip.sample, clip, 1, 3))
            assert(model.type == "Model" and model.vertexCount == 3 and model.indexCount == 3)
            assert(not pcall(model.index, model, 0))
            assert(not pcall(model.vertex, model, 4))
            local sx, sy = 0, 0
            for i = 1, model.indexCount do
                local x,y,z,nx,ny,nz,u,v = model:vertex(model:index(i))
                assert(z == 0 and nz == 1 and nx == 0 and ny == 0 and u and v)
                sx, sy = sx + x, sy + y
            end
            assert(sx == 1 and sy == 1)
            for _, path in ipairs({"missing.wav", "colors.bmp\0bad", "../colors.bmp"}) do
                local bad, reason = Resources.load(path)
                assert(bad == nil and type(reason) == "string" and #reason > 0)
                bad, reason = Resources.watch(path)
                assert(bad == nil and type(reason) == "string" and #reason > 0)
            end
        end

        function Update()
            frame = frame + 1
            if frame == 2 then
                local r,g,b = pixel(live,1,1)
                assert(r == 0 and g == 0 and b == 255 and live.error == nil)
                replacement = assert(live:reload())
                assert(replacement.version ~= image.version)
                assert(replacement.version == live.version and image:reload().version == live.version)
                assert(clip:sample(2,1) == 0.5 and clip:reload() == nil)
                assert(audio.error and audio:sample(2,1) == 0.5 and audio.version == clip.version)
            elseif frame == 3 then
                local bad, reason = replacement:reload()
                assert(bad == nil and type(reason) == "string" and #reason > 0)
                assert(type(live.error) == "string" and #live.error > 0)
                assert(live.version == replacement.version and live:reload() == nil)
                local r,g,b = live:pixel(1,1)
                assert(r == 0 and g == 0 and b == 255)
            elseif frame == 4 then
                assert(live.error == nil and live.version ~= replacement.version)
                local r,g,b = live:pixel(1,1)
                assert(r == 0 and g == 255 and b == 0)
                assert(audio.error == nil and audio.version ~= clip.version)
            end
            assert(image:pixel(1,1) == 255)
            if replacement then
                local r,g,b = replacement:pixel(1,1)
                assert(r == 0 and g == 0 and b == 255)
            end
            if frame == 4 then
                replacement, image, live, clip, audio = nil, nil, nil, nil, nil
                collectgarbage("collect")
            end
            self.setPosition(frame, 0, 0)
        end
    )"));

    auto runtime = MUST(Runtime::create({.workers = 4, .assetRoot = root, .headless = true}));
    for (int i = 1; i < argc; ++i) MUST(runtime.loadModule(argv[i]));
    std::array<GameObject*, 8> readers;
    for (auto& unit : readers) {
        unit = MUST(runtime.createObject("reader"));
        MUST(unit->addBehaviour("Lua", "assets.lua"));
    }
    auto tick = [&](float frame) {
        MUST(runtime.tick(0.1f));
        for (auto* unit : readers) CHECK(unit->transform().position.x == frame);
    };
    tick(1);
    MUST(runtime.unloadModule("AlphaAudio"));
    MUST(runtime.loadModule(argv[3]));
    std::swap(bmp[54], bmp[56]);
    MUST(writeDocumentFile(root / "colors.bmp", bmp));
    MUST(runtime.invalidateResource("colors.bmp"));
    tick(2);
    MUST(writeDocumentFile(root / "colors.bmp", "invalid"));
    test::edited(runtime, "colors.bmp");
    tick(3);
    MUST(runtime.loadModule(argv[4]));
    std::swap(bmp[54], bmp[55]);
    MUST(writeDocumentFile(root / "colors.bmp", bmp));
    tick(4);

#ifdef ALPHA_TEST_PLAYBACK
    MUST(writeDocumentFile(root / "play.lua", R"(
        local play = Engine.Audio.play
        local frame = 0
        function Start()
            assert(play("missing.wav") == false)
        end
        function Update()
            frame = frame + 1
            assert(play("tone.wav") == (self.name ~= "muted"))
            self.setPosition(frame, 0, 0)
        end
    )"));
    for (auto* reader : readers) reader->setActive(false);
    auto* muted = MUST(runtime.createObject("muted"));
    MUST(muted->addBehaviour("Lua", "play.lua"));
    MUST(runtime.tick(0.1f));
    CHECK(muted->transform().position.x == 1);

    auto playback = MUST(Runtime::create({.workers = 4, .assetRoot = root, .headless = false}));
    for (int i : {1, 2, 4}) MUST(playback.loadModule(argv[i]));
    std::array<GameObject*, 8> speakers;
    for (auto& speaker : speakers) {
        speaker = MUST(playback.createObject("speaker"));
        MUST(speaker->addBehaviour("Lua", "play.lua"));
    }
    MUST(playback.tick(0.1f));
    for (auto* speaker : speakers) CHECK(speaker->transform().position.x == 1);
    MUST(playback.loadModule(argv[4]));
    MUST(playback.tick(0.1f));
    for (auto* speaker : speakers) CHECK(speaker->transform().position.x == 2);
#endif
}
