#pragma once

#include <Alpha/Engine/PlayerInput2D.hpp>
#if !ALPHA_PS1
#include <map>
#endif
#if ALPHA_PLAY_MODULE && !ALPHA_PS1 && !ALPHA_MEGADRIVE
#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Contracts/Transform.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <string_view>
#include <utility>
#endif

namespace Alpha::Engine {
#if ALPHA_PLAY_MODULE && !ALPHA_PS1 && !ALPHA_MEGADRIVE
// Only an explicitly routed Play instance owns these slots. The game still
// maps physical and remote controller inputs to its own command type.
class PlayerRouting {
public:
    enum class Mode { KeyboardPad, Pads, Split, Server, Host, Client };
    struct Binding {
        int keyboard{-1}, pad{-1};
        bool split{}, remote{};
    };
    struct Sample {
        GameInput keys{};
        Point2D stick{};
    };
    using Clock = std::chrono::steady_clock;
    static constexpr unsigned players = 8;

private:
    struct Slot {
        Sample sample{};
        Clock::time_point expires{};
    };
    std::array<Slot, players> slots_{};
    Mode mode_;
    unsigned local_;
    bool automatic_;
    static inline thread_local PlayerRouting* current_{};

    static constexpr unsigned short mask(GameButton button) { return static_cast<unsigned short>(button); }
    static constexpr unsigned short arrows = static_cast<unsigned short>(GameButton::Left) |
        static_cast<unsigned short>(GameButton::Right) | static_cast<unsigned short>(GameButton::Up) |
        static_cast<unsigned short>(GameButton::Down);

public:
    class Scope {
        PlayerRouting* previous_;
    public:
        explicit Scope(PlayerRouting* routing) : previous_(std::exchange(current_, routing)) {}
        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;
        ~Scope() { current_ = previous_; }
    };
    static PlayerRouting* current() { return current_; }
    static constexpr Result<Mode> mode(std::string_view name) {
        if (name == "keyboard-pad") return Mode::KeyboardPad;
        if (name == "pads") return Mode::Pads;
        if (name == "split") return Mode::Split;
        if (name == "server") return Mode::Server;
        if (name == "host") return Mode::Host;
        if (name == "client") return Mode::Client;
        return fail("Unknown project input mode");
    }
    PlayerRouting(Mode mode, unsigned player, bool automatic)
        : mode_(mode), local_(player - 1), automatic_(automatic) {}
    bool automatic() const { return automatic_; }
    bool client() const { return mode_ == Mode::Client; }
    constexpr Binding binding(unsigned port) const {
        if (port >= players) return {};
        switch (mode_) {
        case Mode::KeyboardPad:
            if (!port) return {.keyboard = 0};
            if (port == 1) return {.pad = 0};
            return {};
        case Mode::Pads: return {.pad = int(port)};
        case Mode::Split: return port < 2 ? Binding{.keyboard = int(port), .split = true} : Binding{};
        case Mode::Host: if (!port) return {0, 0}; [[fallthrough]];
        case Mode::Server: return {.remote = true};
        case Mode::Client: return port == local_ ? Binding{0, 0} : Binding{};
        }
        return {};
    }

    // Three half-range axes always fit the prediction wire's unit sphere.
    // A simultaneous button press never reduces the movement axes.
    static constexpr Vec3 encode(Vec3 axes) {
        return {axes.x * .5f, axes.y * .5f, axes.z > 0 ? .5f : axes.z < 0 ? -.5f : 0.f};
    }
    void receive(unsigned player, Vec3 encoded, float dt, Clock::time_point now = Clock::now()) {
        if (!player || player > players || !binding(player - 1).remote) return;
        auto& slot = slots_[player - 1];
        if (now >= slot.expires) slot.sample = {};
        // The wire truncates each component towards zero to 63 signed steps.
        auto decode = [](float value) { return std::clamp(value * (127.f / 63.f), -1.f, 1.f); };
        const Point2D stick{decode(encoded.x), decode(encoded.y)};
        unsigned short held = encoded.z > 0 ? mask(GameButton::Cross) : encoded.z < 0 ? mask(GameButton::Circle) : 0;
        if (stick.x < -.5f) held |= mask(GameButton::Left);
        if (stick.x >  .5f) held |= mask(GameButton::Right);
        if (stick.y < -.5f) held |= mask(GameButton::Down);
        if (stick.y >  .5f) held |= mask(GameButton::Up);
        auto& keys = slot.sample.keys;
        keys.pressed |= held & ~keys.buttons;
        keys.buttons = held;
        slot.sample.stick = stick;
        slot.expires = now + std::chrono::milliseconds(std::max(250, int(3000 * dt)));
    }
    Sample read(unsigned port, Clock::time_point now = Clock::now()) {
        if (port >= players) return {};
        auto& slot = slots_[port];
        if (now >= slot.expires) slot.sample = {};
        const auto value = slot.sample;
        slot.sample.keys.pressed = 0;
        return value;
    }
    template<class Commands>
    Commands sample(unsigned port, auto& device, auto& window) {
        Commands input{};
        const auto route = binding(port);
        if (route.keyboard >= 0 && window) {
            if constexpr (requires { input.keyboard(*window, route.keyboard, route.split); })
                input.keyboard(*window, route.keyboard, route.split);
            else if constexpr (requires { input.keyboard(*window, MovementKeys{}); }) {
                constexpr MovementKeys splitKeys[]{{{4,4}, {7,7}, {26,26}, {22,22}},
                                                    {{80,80}, {79,79}, {82,82}, {81,81}}};
                input.keyboard(*window, route.split ? splitKeys[route.keyboard] : MovementKeys{});
            } else if constexpr (requires { input.keyboard(*window); }) {
                if (!route.keyboard) input.keyboard(*window);
            }
        }
        auto apply = [&](GameInput keys, Point2D stick, Point2D aim) {
            if constexpr (requires { input.applyPad(keys, stick, aim); }) input.applyPad(keys, stick, aim);
            else if constexpr (requires { input.applyPad(keys); }) input.applyPad(keys);
        };
        if (route.remote) {
            auto value = read(port);
            // Keep analog motion, but supply D-pad edges for menu navigation.
            if constexpr (requires { input.applyPad(value.keys, value.stick, Point2D{}); })
                value.keys.buttons &= ~arrows;
            apply(value.keys, value.stick, {});
        } else if constexpr (requires { device.gamepad.readPort(0); }) {
            if (route.pad >= 0) {
                const auto pad = device.gamepad.readPort(unsigned(route.pad));
                apply(pad.buttons, pad.stick, pad.aim);
            }
        }
        return input;
    }
};
#endif

template<class Commands>
class PlayerPorts {
    struct Port {
        PlayerInput2D device;
        Commands commands;
#if !ALPHA_PS1
        bool active{};
#endif
    };
#if ALPHA_PS1
    Port ports_[2]{};
#else
    Port primary_;
    std::map<int, Port> ports_;
#endif

  public:
#if ALPHA_PLAY_MODULE && !ALPHA_PS1 && !ALPHA_MEGADRIVE
    // Persist sampled commands only. Neither device handles nor polling state
    // may cross a module or process boundary.
    using ReplayInputs = std::map<int, Commands>;
    void captureReplay(ReplayInputs& samples) const {
        samples.emplace(0, primary_.commands);
        for (const auto& [id, slot] : ports_)
            if (slot.active) samples.emplace(id, slot.commands);
    }
    bool restoreReplay(ReplayInputs&& samples) {
        if (samples.empty() || samples.begin()->first != 0) return false;
        ports_.clear();
        for (auto& [id, command] : samples) {
            auto& slot = id ? ports_[id] : primary_;
            slot.active = true;
            slot.commands = std::move(command);
        }
        return true;
    }
#endif
    // Copy sampled values only. Gamepad handles stay with the device that polled them.
    void transfer(const PlayerPorts& source, auto&& copy) {
#if ALPHA_PS1
        for (unsigned i = 0; i < 2; ++i) copy(ports_[i].commands, source.ports_[i].commands);
#else
        copy(primary_.commands, source.primary_.commands);
        for (auto& [id, slot] : ports_) slot.active = false;
        for (const auto& [id, slot] : source.ports_) {
            if (!slot.active) continue;
            auto& target = ports_[id];
            target.active = true;
            copy(target.commands, slot.commands);
        }
        for (auto it = ports_.begin(); it != ports_.end();)
            if (!it->second.active) it = ports_.erase(it);
            else ++it;
#endif
    }
    void eachCommand(auto&& visit) {
#if ALPHA_PS1
        for (auto& port : ports_) visit(port.commands);
#else
        visit(primary_.commands);
        for (auto& [id, port] : ports_) if (port.active) visit(port.commands);
#endif
    }
    const Commands& forPlayer(int player) const {
        static constexpr Commands idle{};
#if ALPHA_PS1
        return unsigned(player) < sizeof(ports_) / sizeof(Port) ? ports_[player].commands : idle;
#else
        if (!player) return primary_.commands;
        auto it = ports_.find(player);
        return it != ports_.end() && it->second.active ? it->second.commands : idle;
#endif
    }
    void sample(auto& runtime, [[maybe_unused]] auto&& enumerate) {
#if ALPHA_PS1
        unsigned port = 0;
        for (auto& slot : ports_)
            slot.commands = slot.device.template read<Commands>(runtime, port++);
#else
        for (auto& [_, slot] : ports_) slot.active = false;
        enumerate([&](int id) {
            if (id > 0) ports_[id].active = true;
        });
        auto second = ports_.find(1);
        const bool split = second != ports_.end() && second->second.active;
        auto window = runtime.windows().main();
        auto poll = [&](Port& slot, unsigned id) {
#if ALPHA_PLAY_MODULE && !ALPHA_MEGADRIVE
            if (auto* routing = PlayerRouting::current()) {
                slot.commands = routing->sample<Commands>(id, slot.device, window);
                return;
            }
#endif
            Commands input{};
            if constexpr (requires { input.keyboard(*window, id, split); })
                if (id < 2 && window) input.keyboard(*window, id, split);
            slot.commands = slot.device.read(runtime, id, input);
        };
        poll(primary_, 0);
        for (auto it = ports_.begin(); it != ports_.end();) {
            if (!it->second.active) it = ports_.erase(it);
            else {
                poll(it->second, unsigned(it->first));
                ++it;
            }
        }
#endif
    }
};
}
