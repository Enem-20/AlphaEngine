#include "Check.hpp"
#include "../src/tools/editor/play/ProjectDevices.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Engine/SceneSession.hpp>

using namespace Alpha::Engine;
using namespace std::chrono_literals;
using Mode = PlayerRouting::Mode;

namespace {
struct Keyboard {
    int right{};
    bool isKeyDown(int key) const { return key == right; }
};
struct Device {
    struct Pad {
        struct Value {
            GameInput buttons{};
            Point2D stick{}, aim{};
        };
        int reads{};
        Value readPort(unsigned id) {
            ++reads;
            return {.stick = {0, id ? -1.f : 1.f}};
        }
    } gamepad;
};
struct Commands {
    Controls2D motion;
    GameInput buttons;
    int keyboardId{-1};
    bool split{};
    void keyboard(Keyboard&, int id, bool shared) { keyboardId = id; split = shared; }
    void applyPad(GameInput keys, Point2D stick, Point2D look) {
        motion.applyPad(keys, stick, look);
        buttons = keys;
    }
};
struct WindowsStub {
    Keyboard keys;
    Keyboard* main() { return &keys; }
    auto& windows() { return *this; }
};

void localDevices() {
    WindowsStub runtime;
    auto* window = runtime.windows().main();
    Device device;
    PlayerRouting pair{MUST(PlayerRouting::mode("keyboard-pad")), 1, false};
    auto primary = pair.sample<Commands>(0, device, window);
    CHECK(primary.keyboardId == 0 && !primary.split && !device.gamepad.reads);
    auto second = pair.sample<Commands>(1, device, window);
    CHECK(second.keyboardId == -1 && second.motion.direction.y == 1 && device.gamepad.reads == 1);
    PlayerRouting pads{MUST(PlayerRouting::mode("pads")), 1, false};
    primary = pads.sample<Commands>(0, device, window);
    second = pads.sample<Commands>(1, device, window);
    CHECK(primary.keyboardId == -1 && second.keyboardId == -1);
    CHECK(primary.motion.direction.y == 1 && second.motion.direction.y == -1);
    PlayerRouting split{MUST(PlayerRouting::mode("split")), 1, false};
    CHECK_ERROR(PlayerRouting::mode("unknown"));
    CHECK(!PlayerRouting::current());
    PlayerPorts<Controls2D> ports;
    {
        PlayerRouting::Scope use(&split);
        window->right = 7;
        ports.sample(runtime, [](auto enable) { enable(1); });
        CHECK(ports.forPlayer(0).direction.x == 1 && !ports.forPlayer(1).direction.x);
        window->right = 79;
        ports.sample(runtime, [](auto enable) { enable(1); });
        CHECK(!ports.forPlayer(0).direction.x && ports.forPlayer(1).direction.x == 1);
        PlayerRouting client{Mode::Client, 2, true};
        {
            PlayerRouting::Scope nested(&client);
            ports.sample(runtime, [](auto enable) { enable(1); enable(2); });
            CHECK(!ports.forPlayer(0).direction.x && ports.forPlayer(1).direction.x == 1);
            CHECK(!ports.forPlayer(2).direction.x && !client.binding(0).remote);
        }
        CHECK(PlayerRouting::current() == &split);
    }
    CHECK(!PlayerRouting::current());
}

void timeout() {
    PlayerRouting host{Mode::Host, 1, true}, server{Mode::Server, 1, true};
    CHECK(host.binding(0).keyboard == 0 && host.binding(0).pad == 0 && host.binding(1).remote);
    CHECK(server.binding(0).remote && server.binding(7).remote && !server.binding(8).remote);
    const auto now = PlayerRouting::Clock::time_point{};
    const auto axes = PlayerRouting::encode({1, -1, 1});
    host.receive(1, axes, .02f, now);
    CHECK(!host.read(0, now).keys.buttons);
    host.receive(2, axes, .02f, now);
    host.receive(2, axes, .02f, now);
    auto pressed = host.read(1, now);
    CHECK(pressed.keys.held(GameButton::Right) && pressed.keys.held(GameButton::Down));
    CHECK(pressed.keys.down(GameButton::Cross) && pressed.keys.held(GameButton::Cross));
    CHECK(!host.read(1, now + 20ms).keys.pressed);
    host.receive(2, axes, .02f, now + 30ms);
    auto held = host.read(1, now + 200ms);
    CHECK(!held.keys.pressed && held.keys.held(GameButton::Cross));
    auto idle = host.read(1, now + 280ms);
    CHECK(!idle.keys.buttons && !idle.keys.pressed && idle.stick == Point2D{});
    host.receive(2, PlayerRouting::encode({0, 0, -1}), 1, now + 500ms);
    CHECK(host.read(1, now + 1500ms).keys.down(GameButton::Circle));
    CHECK(!host.read(1, now + 3500ms).keys.buttons);
}

struct Adapter {
    struct Scenes {
        Net::SceneSession session;
        Net::ScenePrediction prediction;
        NetworkSession settings;
        const Net::SceneCredentials* credentials{};
        bool host{};
        auto& network() { return session; }
        void networkHost(bool local) { host = local; }
        void networkCredentials(const Net::SceneCredentials* value) { credentials = value; }
        void networkOverride(const NetworkSession& spec) { settings = spec; }
        Status networkSimulation(unsigned schema, Net::PredictionStep step) { return prediction.simulator(schema, step); }
        Status networkInput(Vec3 axes) { return host ? prediction.hostInput(axes) : prediction.input(axes); }
    } scenes;
    std::unique_ptr<PlayerRouting> routes;
    static Adapter& debugGame(void* data) { return *static_cast<Adapter*>(data); }
    static auto& devices(void* data) { return debugGame(data).routes; }
    GameObject* add(Runtime& runtime, unsigned player) {
        auto* object = MUST(runtime.createObject("Actor"));
        MUST(object->addComponent(NetworkIdentity{player, {}}));
        MUST(object->addComponent(NetworkTransform{}));
        MUST(object->addComponent(NetworkPrediction{player, 30}));
        MUST(scenes.prediction.add(*object, player));
        return object;
    }
    void start() {
        auto& s = scenes;
        MUST(s.session.open(s.settings, s.prediction.schema(123, 30), 1, nullptr, s.credentials));
        if (s.host) MUST(s.session.reserveHost());
    }
    void frame(Runtime& runtime, unsigned now) {
        PlayerRouting::Scope scope(routes.get());
        MUST(scenes.session.tick(runtime, [](auto out) -> Status { out[0] = 1; return {}; },
                                  [](auto) -> Status { return {}; }, scenes.prediction, now));
    }
};
struct Unsupported {
    static int& debugGame(void* data) { return *static_cast<int*>(data); }
};
constexpr auto members = [](const char*) -> std::span<const unsigned> { return {}; };
constexpr auto api = Editor::projectNetworkBinding<Adapter>(members);
static_assert(api.compatible());

void session(Runtime& runtime, bool automatic) {
    Adapter host, client;
    CHECK_ERROR(api.input(nullptr, {}));
    auto* p1 = host.add(runtime, 1);
    auto* p2 = host.add(runtime, 2);
    client.add(runtime, 1);
    client.add(runtime, 2);
    CHECK_ERROR(api.local(&host));
    CHECK_ERROR(api.configure(&host, {.role = 3}, nullptr));
    MUST(api.configure(&host, {.role = 1, .port = 0}, nullptr));
    MUST(api.devices(&host, "host", 1, automatic));
    host.start();
    MUST(api.configure(&client, {.role = 2, .port = MUST(api.local(&host)).port, .player = 2}, nullptr));
    CHECK_ERROR(api.devices(&client, "client", 0, automatic));
    MUST(api.devices(&client, "client", 2, automatic));
    client.start();
    CHECK_ERROR(api.devices(&client, "client", 1, automatic));
    CHECK_ERROR(api.input(&client, {2, 0, 0}));
    MUST(api.input(&client, {-1, 1, automatic ? 1.f : 0.f}));
    if (!automatic) MUST(api.input(&host, {1, 0, 0}));
    for (unsigned i = 0; i < 20; ++i) {
        client.frame(runtime, 34 * i);
        host.frame(runtime, 34 * i);
        host.frame(runtime, 34 * i);
    }
    CHECK(client.scenes.session.player() == 2 && host.scenes.session.metrics().peers == 1);
    if (!automatic) {
        CHECK(p1->transform().position.x == 20 && !p1->transform().position.y);
        CHECK(p2->transform().position.x < 0 && p2->transform().position.y > 0);
        return;
    }
    CHECK(!p1->transform().position.x && !p2->transform().position.x);
    Device device;
    Keyboard* window{};
    auto remote = host.routes->sample<Commands>(1, device, window);
    CHECK(remote.motion.direction.x < -.999f && remote.motion.direction.y > .999f);
    CHECK(remote.buttons.held(GameButton::Cross) && remote.buttons.down(GameButton::Cross));
    CHECK(!device.gamepad.reads && !client.routes->read(1).keys.buttons);
}
}

int main() {
    constexpr auto unsupported = Editor::projectNetworkBinding<Unsupported>(members);
    CHECK_ERROR(unsupported.configure(nullptr, {}, nullptr));
    localDevices();
    timeout();
    auto runtime = MUST(Runtime::create(Config{.workers = 1, .headless = true}));
    session(runtime, false);
    session(runtime, true);
}
