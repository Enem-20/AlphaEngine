#pragma once

#include "SimulationDebugger.hpp"

namespace Editor {
// Run after starting the synthetic editor scene, before its usual Stop.
inline Status checkSimulationPlayback(auto& play, Runtime& runtime) {
    if (!play.simulation().available) return {};
    if (auto s = play.recordSimulation(runtime); !s) return s;
    if (auto s = play.tick(runtime); !s) return s;
    const auto initial = play.simulation();
    if (!initial.recording || !initial.capacity || initial.tick != initial.total)
        return fail("Play did not enter recording mode");
    // Enough ticks to exercise a seek that spans several editor frames.
    const auto count = std::min(initial.tick + 35, initial.capacity);
    for (auto i = initial.tick; i < count; ++i) {
        play.paused = play.step = true;
        if (auto s = play.tick(runtime); !s) return s;
        const auto state = play.simulation();
        if (state.total != i + 1 || state.tick != state.total || play.step || !play.paused)
            return fail("A recording step must advance exactly one tick");
    }
    if (play.seekSimulation(runtime, count + 1)) return fail("Play accepted a seek beyond the recording");
    auto seek = [&](unsigned target) -> Status {
        if (auto s = play.seekSimulation(runtime,target); !s) return s;
        for (unsigned i = 0; i <= count; ++i) {
            if (auto s = play.tick(runtime); !s) return s;
            const auto state = play.simulation();
            if (state.mismatch) return fail("Recorded scene diverged during seek at tick " + std::to_string(state.mismatch));
            if (!state.replaying || !play.paused || state.total != count || state.tick > target)
                return fail("Seek lost the recording or advanced past its target");
            if (!state.seeking && state.tick == target) return {};
        }
        return fail("Seek did not reach its target");
    };
    if (auto s = seek(0); !s) return s;
    if (auto s = seek(count-1); !s) return s;
    play.step = true;
    if (auto s = play.tick(runtime); !s) return s;
    const auto last = play.simulation();
    if (!play.paused || last.mismatch || last.tick != count || !last.atEnd())
        return fail("Single-step replay did not stop at its last tick");
    if (auto s = seek(0); !s) return s;
    // Seeking backwards reconstructs the scene. Reacquire the synthetic root.
    auto* root = play.object(runtime, 1);
    if (!root) return fail("Play lost the hierarchy after rewinding");
    root->transform().position.x += 8;
    play.step = true;
    if (auto s = play.tick(runtime); !s) return s;
    const auto mismatch = play.simulation();
    if (!play.paused || mismatch.mismatch != 1 || mismatch.actual == mismatch.expected ||
        !mismatch.reason.contains("position"))
        return fail("Moving the root did not report a first-tick position mismatch");
    if (auto s = play.replaySimulation(runtime); !s) return s;
    if (auto s = play.tick(runtime); !s) return s;
    if (!play.simulation().replaying || play.simulation().mismatch) return fail("Could not restart replay");
    if (auto s = play.endSimulation(); !s) return s;
    const auto live = play.simulation();
    if (live.total || live.replaying || live.recording || live.seeking) return fail("Play did not release the tape");
    return {};
}

inline Status checkSimulationDebugger(Surface& ui, Runtime& runtime) {
    using Info = Alpha::Engine::Authoring::SimulationInfo;
    using Draw = Alpha::Engine::Authoring::DebugDraw;
    struct Session {
        Info state{};
        bool paused{}, step{};
        unsigned seeks{};
        std::filesystem::path saved, loaded;
        Status saveSimulation(const std::filesystem::path& path) { saved = path; return {}; }
        Status loadSimulation(const std::filesystem::path& path) { loaded = path; return {}; }
        bool playing() const { return true; }
        Info simulation() const { return state; }
        Status recordSimulation(Runtime&, unsigned seed) {
            state = {.available=true, .recording=true, .hz=60, .capacity=100, .seed=seed};
            return {};
        }
        Status seekSimulation(Runtime&, unsigned tick) {
            ++seeks;
            state.tick = tick;
            paused = true;
            return {};
        }
        Status replaySimulation(Runtime&) {
            state.recording = paused = false;
            state.replaying = true;
            state.tick = 0;
            return {};
        }
        Status endSimulation() {
            state = {.available=true};
            return {};
        }
    } play;
    SimulationDebugger panel;
    DebugDrawPanel geometry;
    auto draw = [&](PointerState pointer = {}, int width = 667) {
        ui.begin(nullptr);
        ui.mouse = pointer;
        if (pointer.pressed) panel.blur();
        panel.draw(ui,{115,1,width-115,21},{0,25,width,160},runtime,play,geometry);
    };
    auto click = [&](int x, int y) {
        draw({.x=float(x),.y=float(y),.pressed=true,.inside=true});
    };
    click(30,35);
    if (play.state.recording) return fail("Recording available in unsupported Play");
    play.state.available = true;
    click(450,107);
    panel.events({{{},"4294967296"},{{Key::Enter},{}}},nullptr);
    click(30,35);
    if (play.state.recording) return fail("Simulation accepted an overflowing seed");
    click(450,107);
    panel.events({{{},"0"},{{Key::Enter},{}}},nullptr);
    click(30,35);
    if (!play.state.recording || play.state.seed != 0) return fail("Simulation did not preserve the seed");
    click(155,35);
    if (!play.state.recording || play.state.replaying) return fail("Empty recording replayed");
    click(310,35);
    if (!play.paused) return fail("Pause did not freeze recording");
    click(310,35);
    if (play.paused) return fail("Resume did not resume recording");
    play.state.tick = play.state.total = 100;
    click(155,35);
    click(435,35);
    if (!play.state.replaying || !play.paused || !play.step) return fail("Replay or single tick failed");
    play.paused = play.step = false;
    draw({.x=110,.y=58,.down=true,.pressed=true,.inside=true});
    draw({.x=256,.y=58,.down=true,.inside=true});
    if (!play.paused || play.seeks) return fail("Timeline should pause during drag and seek on release");
    draw({.x=256,.y=58,.released=true,.inside=true});
    if (play.seeks != 1 || play.state.tick != 50) return fail("Timeline did not map release to a single tick");
    click(378,35);
    if (play.state.tick != 49) return fail("Back did not seek to the previous tick");
    click(2,58);
    click(378,35);
    if (play.state.tick || play.seeks != 3) return fail("Cannot cross tick zero");
    click(510,58);
    if (play.state.tick != 100) return fail("Cannot reach the final tick");
    click(530,58);
    panel.events({{{},"101"},{{Key::Enter},{}}},nullptr);
    draw();
    if (!panel.typing() || play.seeks != 4) return fail("Out-of-range input moved the timeline");
    click(530,58);
    panel.events({{{},"23"},{{Key::Enter},{}}},nullptr);
    draw();
    if (panel.typing() || play.state.tick != 23) return fail("Cannot seek to a typed tick");
    click(30,107);
    panel.events({{{},"../bad"},{{Key::Enter},{}}},nullptr);
    click(339,107);
    if (!play.loaded.empty()) return fail("Replay slot accepted a path");
    click(30,107);
    panel.events({{{},"test_movement-43"},{{Key::Enter},{}}},nullptr);
    click(249,107);
    if (play.saved.empty()) click(249,107); // an existing slot needs confirmation
    click(339,107);
    if (play.saved != project.root / "build/replays/test_movement-43.areplay" || play.saved != play.loaded)
        return fail("Replay UI did not reuse the chosen project slot");
    click(15,83);
    click(105,83);
    auto* overlay = geometry.begin(runtime,{0,0,640,360},0);
    if (!overlay || !overlay->enabled(Draw::Colliders) || !overlay->enabled(Draw::Paths))
        return fail("Simulation controls did not enable Play geometry");
    ui.begin(nullptr);
    ui.mouse = {.x=600,.y=32,.pressed=true,.inside=true};
    geometry.draw(ui,{0,0,667,21},{0,25,667,100},true,false);
    if (geometry.enabled(Draw::Paths) || !geometry.enabled(Draw::Colliders))
        return fail("Debug Draw and Simulation do not share NPC paths for the default renderer");
    play.state.mismatch = play.state.tick;
    play.state.expected = 37;
    play.state.actual = 93;
    play.state.reason = "Position";
    click(435,35);
    if (play.step) return fail("Diverged replay allowed another tick");
    bool details = false;
    runtime.each<GameObject>([&](const GameObject& item) {
        if (const auto* text = item.getComponent<UI::Text>(); text && ui.owns(item.id()))
            details |= text->text.contains("Position") && text->text.contains("Expected 37") && text->text.contains("Actual 93");
    });
    if (!details) return fail("Mismatch reason or recorded and replayed values missing");
    draw({},154);
    click(248,35);
    if (play.state.total || play.state.replaying) return fail("Live did not clear the recording");
    ui.begin(nullptr);
    return ui.finish();
}
}
