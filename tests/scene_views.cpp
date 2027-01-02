#include "Check.hpp"
#include <Alpha/Engine/CameraRigSystem.hpp>
#include <Alpha/Engine/SceneApplication.hpp>
#include <chrono>
#include <numeric>
#include <random>

using namespace Alpha::Engine;
namespace views = Alpha::Engine::Game::scene_detail;

static constexpr SplitScreen automatic;
static_assert(automatic.views({10, 15, 101, 50})[1].x == 61);
static_assert(automatic.views({10, 15, 50, 101})[0].height == 49);
static constexpr unsigned sources[]{22, 410, 65535, 2, 11, 35, 101, 72, 7, 125, 33, 19, 27, 405, 1, 8};
static constexpr auto slots = Levels::SourceIndex::packed(sources);
static_assert(Levels::SourceIndex::find(sources, std::size(sources), slots.data(), 65535) == 2);
static_assert(Levels::SourceIndex::find(sources, std::size(sources), slots.data(), 8) == 15);
static_assert(Levels::SourceIndex::find(sources, std::size(sources), slots.data(), 3) == std::size(sources));

struct ScreenRuntime {
    GameFrame frame;
    GameFrame& draw() { return frame; }
};

struct Cameras {
    struct Eye {
        unsigned source{};
        bool active() const { return source != 0; }
        unsigned id() const { return source + 100; }
    } eyes[2]{{7}, {9}};
    unsigned ids[2]{7, 9};
    Levels::Level level{"Test", nullptr, 2, -1, 320, 240, ids};
    Levels::View view{10, 20, 102, 100};
    int viewPlayer{-1}, viewCamera{-1};
    unsigned revision() const { return 0; }
    unsigned objectCount() const { return level.count; }
    const auto& currentLevel() const { return level; }
    Eye* object(ScreenRuntime&, unsigned index) { return &eyes[index]; }
};

struct Follow {
    struct Actor {
        int player{};
        Point2D position() const { return {float(player + 1), 0}; }
    } actors[2]{{0}, {1}};
    Actor* focus(int player) { return player >= 0 && player < 2 ? &actors[player] : nullptr; }
};
struct State {
    CameraProjection2D view;
    int camera{5}, player{7};
    Point2D position(const Cameras::Eye& eye) const { return {float(eye.source), 0}; }
};

static void clipping() {
    GameFrame frame;
    Material style;
    style.scaleU = 2;
    CHECK(frame.fill(0, 0, 60, 50, 0xffffff, {0, &style}));
    DrawCommand diagonal{{{25, 0}, {50, 25}, {25, 50}, {0, 25}}, 0x101010};
    diagonal.layer = DrawCommand::Layer::Canvas;
    CHECK(frame.submit(diagonal));
    CHECK(frame.fill(0, 0, 10, 10, 0x020202));
    CHECK(frame.fill(26, 21, 2, 2, 0x030303));
    MUST(views::ViewClip({15, 10, 30, 25}).apply(frame, 0));
    const auto result = frame.frame();
    CHECK(result.count >= 4 && result.commands[result.count-1].color == 0x030303);
    CHECK(result.commands[0].surface.material->scaleU == 1 && result.commands[0].surface.material->offsetU == .5f);
    CHECK(style.scaleU == 2 && style.offsetU == 0);
    for (unsigned i = 0; i < result.count; ++i) {
        const auto& cmd = result.commands[i];
        CHECK(cmd.layer == DrawCommand::Layer::Default);
        for (auto point : cmd.points)
            CHECK(point.x >= 15 && point.x <= 45 && point.y >= 10 && point.y <= 35);
        if (i && i + 1 < result.count) CHECK(cmd.mapping.mapped && cmd.color == 0x101010);
    }
}

// Run test_scene_views --bench in Release. Use identical queries for each
// pair and alternate the order so the same path does not always run first.
static void benchmark() {
    using Clock = std::chrono::steady_clock;
    struct Sample { double ns; std::uint64_t sum; };
    std::minstd_rand random(12345);
    std::puts("Source ID lookup, median of 7 pairs, 75% hits and 25% missing reference");
    for (unsigned n : {2u, 8u, 15u, 16u, 17u, 32u, 42u, 128u, 256u, 910u, 4096u}) {
        std::vector<unsigned> ids(n);
        Levels::SourceIndex index;
        std::iota(ids.begin(), ids.end(), 1u);
        std::shuffle(ids.begin(), ids.end(), random);
        for (auto& id : ids) id *= 97531u;
        const auto capacity = Levels::SourceIndex::capacity(n);
        const Levels::Level scene{"Test", nullptr, n, -1, 320, 240, ids.data(), capacity ? &index : nullptr};
        CHECK(!scene.sourceIndexBytes());
        CHECK(scene.prepareSourceIndex() == (capacity != 0));
        std::vector<unsigned> queries(n < 1024 ? 300000 : 70000);
        for (auto& id : queries) id = random() % 4 ? ids[random() % n] : ~0u;
        auto measure = [&](auto find) {
            const auto start = Clock::now();
            std::uint64_t sum{};
            for (unsigned id : queries) sum += find(id);
            const auto elapsed = std::chrono::duration<double, std::nano>(Clock::now() - start);
            return Sample{elapsed.count() / queries.size(), sum};
        };
        auto scan = [&](unsigned id) {
            if (id && scene.sourceIds)
                for (unsigned i = 0; i < scene.count; ++i)
                    if (scene.sourceIds[i] == id) return i;
            return scene.count;
        };
        auto lookup = [&](unsigned id) { return scene.sourceSlot(id); };
        std::array<double, 7> linear{}, indexed{};
        for (unsigned i = 0; i < linear.size(); ++i) {
            auto a = i % 2 ? measure(scan) : measure(lookup);
            auto b = i % 2 ? measure(lookup) : measure(scan);
            CHECK(a.sum == b.sum);
            linear[i] = i % 2 ? a.ns : b.ns;
            indexed[i] = i % 2 ? b.ns : a.ns;
        }
        std::ranges::sort(linear);
        std::ranges::sort(indexed);
        std::printf("%4u objects, %5zu bytes, linear %.2f ns, sourceSlot %.2f ns\n",
                    n, scene.sourceIndexBytes(), linear[3], indexed[3]);
    }
}

int main(int argc, char** argv) {
    clipping();
    ScreenRuntime runtime;
    Cameras scenes;
    camera_detail::Scene lookup{runtime, scenes};
    CHECK(lookup.find(9) == &scenes.eyes[1] && !lookup.find(11));
    std::tuple<State, Follow> resources;
    const auto& camera = std::get<State>(resources);
    SplitScreen settings;
    unsigned paints{};
    auto draw = [&]() -> Status {
        CHECK(camera.player == int(paints));
        CHECK(camera.view.centre.x == float(paints + 1));
        CHECK(camera.view.halfWidth == 4);
        CHECK(runtime.draw().fill(0, 0, 200, 200, 0xffffff));
        ++paints;
        return {};
    };
    MUST(views::paintViews(runtime, scenes, settings, resources, draw));
    CHECK(paints == 2 && scenes.view.width == 102 && scenes.view.x == 10 && scenes.viewPlayer == -1);
    CHECK(camera.player == 7 && camera.camera == 5 && camera.view.halfWidth == 12 && camera.view.centre.x == 0);
    auto frame = runtime.draw().frame();
    CHECK(frame.splitScreen() && frame.splitScreen()->views[1].x == 62);
    CHECK(frame.count == 3);
    CHECK(frame.commands[0].points[0].x == 10 && frame.commands[0].points[2].x == 60);
    CHECK(frame.commands[1].points[0].x == 62 && frame.commands[1].points[2].x == 112);
    CHECK(frame.commands[2].points[0].x == 60 && frame.commands[2].points[2].x == 62);

    runtime.draw().begin();
    CHECK(!runtime.draw().frame().splitScreen());
    settings.layout = 2;
    settings.firstCamera = {9};
    settings.secondCamera = {7};
    CHECK_ERROR(views::paintViews(runtime, scenes, settings, resources, [&]() -> Status {
        auto* split = runtime.draw().frame().splitScreen();
        CHECK(split && split->views[0].camera == 109 && split->views[1].camera == 107);
        CHECK(camera.view.centre.x == (camera.player ? 7.f : 9.f));
        CHECK(camera.camera == 1 - camera.player);
        CHECK(runtime.draw().fill(0, 0, 200, 200, 0xffffff));
        if (camera.player) return fail("Test draw failure");
        return {};
    }));
    CHECK(runtime.draw().commandCount() == 0);
    CHECK(!runtime.draw().frame().splitScreen());
    CHECK(scenes.view.height == 100 && scenes.viewCamera == -1 && camera.camera == 5 && camera.player == 7);
    scenes.eyes[1].source = 0;
    settings.secondCamera = {100};
    CHECK(!lookup.find(9));
    paints = 0;
    settings.layout = 1;
    MUST(views::paintViews(runtime, scenes, settings, resources, draw));
    CHECK(paints == 2 && settings.firstCamera.id == 9 && settings.secondCamera.id == 100);
    const auto restored = runtime.draw().frame();
    CHECK(restored.splitScreen() && !restored.splitScreen()->views[0].camera && !restored.splitScreen()->views[1].camera);
    if (argc == 2 && std::string_view(argv[1]) == "--bench") benchmark();
}
