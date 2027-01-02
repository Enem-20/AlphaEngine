#pragma once

#include <Scenes.hpp>
#if __has_include(<components/PlayerInput.hpp>)
#include <components/PlayerInput.hpp>
#include <components/SceneExit.hpp>
#endif
#include <Alpha/Engine/SceneApplication.hpp>
#if ALPHA_PLAY_MODULE && !ALPHA_PS1 && !ALPHA_MEGADRIVE
#include <Alpha/Engine/PlayerPorts.hpp>
#endif
#if ALPHA_SCENE_CHARACTER_MOTOR || (ALPHA_EDITOR && ALPHA_PHYSICS_3D)
#include <Alpha/Engine/CharacterMotor.hpp>
#if ALPHA_SCENE_CHARACTER_LOCOMOTION || ALPHA_EDITOR
#include <Alpha/Engine/CharacterLocomotion.hpp>
#endif
#endif
#if !ALPHA_PS1
#include <vector>
#endif
#if ALPHA_GAMEPAD && !ALPHA_PS1
#include <Alpha/Engine/Gamepad.hpp>
#include <map>
#endif

namespace Gameplay {
using Alpha::Engine::GameInput;

struct LevelInputSystem;

struct LevelInputSource {
    void* context;
    GameInput (*sample)(void*, unsigned);
    GameInput primary = sample ? sample(context, 0) : GameInput{};
    GameInput read(unsigned port) const { return port ? sample(context, port) : primary; }
    const LevelInputSource& forSystem(std::type_identity<LevelInputSystem>) const { return *this; }
    const GameInput& forSystem(auto) const { return primary; }
};

struct LevelInputSystem {
    static constexpr auto phase = Alpha::Engine::Game::Phase::Input;
    struct Resource {
        unsigned destination{};
        bool controlled{};
#if ALPHA_PS1
        GameInput ports[2]{};

        void mergeInput(const Resource& next) {
            for (unsigned i = 0; i < 2; ++i) {
                auto pressed = ports[i].pressed;
                ports[i] = next.ports[i];
                ports[i].pressed |= pressed;
            }
        }
        void consumeEdges() { for (auto& keys : ports) keys.pressed = 0; }

        void reset(unsigned count) {
            destination = count;
            controlled = false;
            ports[0] = ports[1] = {};
        }
        GameInput read(unsigned port) const { return port < 2 ? ports[port] : GameInput{}; }
        GameInput sample(const LevelInputSource& input, unsigned port) {
            if (port >= 2) return {};
            ports[port] = input.read(port);
            return ports[port];
        }
#else
        struct Port { unsigned id; GameInput keys; };
        std::vector<Port> ports;

        void mergeInput(const Resource& next) {
            for (auto& port : ports) {
                auto pressed = port.keys.pressed;
                port.keys = next.read(port.id);
                port.keys.pressed |= pressed;
            }
            for (auto port : next.ports) {
                bool known = false;
                for (const auto& present : ports) known |= port.id == present.id;
                if (!known) ports.push_back(port);
            }
        }
        void consumeEdges() { for (auto& port : ports) port.keys.pressed = 0; }

        void reset(unsigned count) {
            destination = count;
            controlled = false;
            ports.clear();
        }
        GameInput read(unsigned port) const {
            for (const auto& entry : ports)
                if (entry.id == port) return entry.keys;
            return {};
        }
        GameInput sample(const LevelInputSource& input, unsigned port) {
            for (const auto& entry : ports)
                if (entry.id == port) return entry.keys;
            auto keys = input.read(port);
            ports.push_back({port, keys});
            return keys;
        }
#endif
    };

    Alpha::Engine::Status update(Alpha::Engine::Runtime& runtime, Scenes& scenes, float,
                                 const LevelInputSource& input, Resource& frame) {
        return sample(runtime, scenes, input, frame);
    }
    static Alpha::Engine::Status sample(Alpha::Engine::Runtime& runtime, Scenes& scenes,
                                        const LevelInputSource& input, Resource& frame) {
        using Alpha::Engine::GameButton;
        if (!scenes.loaded()) return Alpha::Engine::fail("No scenes loaded");
        frame.reset(scenes.count());
        auto select = [&](GameInput keys) {
            if (keys.down(GameButton::Start)) frame.destination = (scenes.index() + 1) % scenes.count();
            else if (keys.down(GameButton::Select))
                frame.destination = (scenes.index() + scenes.count() - 1) % scenes.count();
        };
        select(frame.sample(input, 0));
        if (frame.destination != scenes.count()) return {};
        return scenes.each<Components::PlayerInput>(runtime, [&](unsigned, auto&, const auto& binding) {
            if (frame.destination == scenes.count() && binding.player > 0)
                select(frame.sample(input, unsigned(binding.player)));
            return Alpha::Engine::Status{};
        });
    }
};

struct LevelMovementSystem {
    static constexpr auto phase = Alpha::Engine::Game::Phase::Physics;
    Alpha::Engine::Status update(Alpha::Engine::Runtime& runtime, Scenes& scenes, float dt,
                                 const GameInput&, LevelInputSystem::Resource& frame) {
        if (frame.destination != scenes.count()) return {};
        drive(runtime, scenes, dt, frame);
#if ALPHA_PHYSICS_2D || ALPHA_PHYSICS_3D
        if (auto result = scenes.simulate(runtime, dt, [](float) {}); !result) return result;
#endif
        scenes.sync(runtime);
        return {};
    }
    static void drive(Alpha::Engine::Runtime& runtime, Scenes& scenes, float dt, LevelInputSystem::Resource& frame) {
        using namespace Alpha::Engine;
        const auto& level = scenes.currentLevel();
        for (unsigned i = 0; i < scenes.objectCount(); ++i) {
            auto* player = scenes.object(runtime, i);
            if (!player || !player->active()) continue;
            const auto* binding = player->getComponent<Components::PlayerInput>();
            if (!binding || binding->player < 0) continue;
            frame.controlled = true;
            const auto port = unsigned(binding->player);
            const auto keys = frame.read(port);
            const int dx = keys.held(GameButton::Right) - keys.held(GameButton::Left);
            const int dy = keys.held(GameButton::Down) - keys.held(GameButton::Up);
#if ALPHA_SCENE_CHARACTER_MOTOR || (ALPHA_EDITOR && ALPHA_PHYSICS_3D)
            if (auto* motor = player->getComponent<Physics::CharacterMotor>()) {
                motor->drive(float(dx), float(dy), keys.down(GameButton::Cross));
#if ALPHA_SCENE_CHARACTER_LOCOMOTION || ALPHA_EDITOR
                if (keys.down(GameButton::Square))
                    if (auto* control = player->getComponent<Physics::CharacterLocomotion>()) control->dash();
#endif
                // Like NPC steering, the starter faces local -Z down the
                // requested path before sampling the world-space root delta.
                if (dx || dy) {
                    const float yaw = dy < 0 ? 45.f : dy > 0 ? 135.f : 90.f;
                    player->transform().rotation.y = dx ? -dx * yaw : dy > 0 ? 180.f : 0.f;
                }
                continue;
            }
#endif
#if ALPHA_PORTABLE_2D
            if (auto* rigid = player->getComponent<Components::RigidBody2D>()) {
                if (rigid->fixed) continue;
                const float speed = 100.f / (scenes.pixelsPerUnit > 0 ? scenes.pixelsPerUnit : 16.f);
                rigid->vx = dx * speed;
                if (rigid->gravity == 0) rigid->vy = dy * speed;
                continue;
            }
#endif
            auto move = [dt](float p, int direction, float end) {
                p += direction * 100.f * dt;
                return p < 0 ? 0.f : p > end ? end : p;
            };
            auto& position = player->transform().position;
            position.x = move(position.x, dx, level.canvasWidth);
            position.y = move(position.y, dy, level.canvasHeight);
        }
    }
};

struct LevelTransitionSystem {
    static constexpr auto phase = Alpha::Engine::Game::between<Alpha::Engine::Game::Phase::Physics,
                                                               Alpha::Engine::Game::Phase::Animation>();
    Alpha::Engine::Status update(Alpha::Engine::Runtime& runtime, Scenes& scenes, float,
                                 const GameInput&, const LevelInputSystem::Resource& frame) {
        return apply(runtime, scenes, frame);
    }
    static Alpha::Engine::Status apply(Alpha::Engine::Runtime& runtime, Scenes& scenes,
                                       const LevelInputSystem::Resource& frame) {
        using namespace Alpha::Engine;
        if (frame.destination != scenes.count()) return scenes.load(runtime, frame.destination);
        if (!frame.controlled) return {};
        for (unsigned i = 0; i < scenes.objectCount(); ++i) {
            auto* exit = scenes.object(runtime, i);
            if (!exit || !exit->active()) continue;
            const auto* trigger = exit->getComponent<Components::SceneExit>();
            if (!trigger || !trigger->enabled) continue;
            const auto* gate = exit->getComponent<Rectangle>();
            if (!gate) continue;
            const auto target = exit->transform().position;
            for (unsigned j = 0; j < scenes.objectCount(); ++j) {
                if (i == j) continue;
                auto* player = scenes.object(runtime, j);
                if (!player || !player->active()) continue;
                const auto* binding = player->getComponent<Components::PlayerInput>();
                if (!binding || binding->player < 0) continue;
                const auto* body = player->getComponent<Rectangle>();
                if (!body) continue;
                const auto& position = player->transform().position;
                const auto dx = (body->width + gate->width) / 2;
                const auto dy = (body->height + gate->height) / 2;
                if (position.x > target.x - dx && position.x < target.x + dx &&
                    position.y > target.y - dy && position.y < target.y + dy)
                    return scenes.load(runtime, (scenes.index() + 1) % scenes.count());
            }
        }
        return {};
    }
};

template<class Systems>
using WithLevelControls = Systems::template Prepend<LevelInputSystem, LevelMovementSystem, LevelTransitionSystem>;
using LevelControlSystems = WithLevelControls<Alpha::Engine::Game::SystemRegistry<>>;

class LevelDevices {
    using Status = Alpha::Engine::Status;
    using Runtime = Alpha::Engine::Runtime;
#if ALPHA_GAMEPAD && !ALPHA_PS1
    struct Pad {
        Alpha::Engine::Gamepad device;
        Alpha::Engine::GameInput keys;
        bool sampled{};

        void sample(unsigned port) {
            using Alpha::Engine::GameButton;
            const auto previous = keys.buttons;
            auto state = device.readPort(port);
            keys = state.buttons;
            if (!keys.held(GameButton::Left) && !keys.held(GameButton::Right) &&
                !keys.held(GameButton::Up) && !keys.held(GameButton::Down)) {
                auto axis = [&](float value, GameButton negative, GameButton positive) {
                    if (value < -.5f) keys.buttons |= static_cast<unsigned short>(negative);
                    if (value > .5f) keys.buttons |= static_cast<unsigned short>(positive);
                };
                axis(state.stick.x, GameButton::Left, GameButton::Right);
                axis(state.stick.y, GameButton::Down, GameButton::Up);
                keys.pressed |= keys.buttons & ~previous;
            }
            sampled = true;
        }
    };
    std::map<unsigned, Pad> pads_;
#endif

public:
#if ALPHA_GAMEPAD && !ALPHA_PS1
    Alpha::Engine::GameInput samplePrimaryPad() {
#if ALPHA_PLAY_MODULE && !ALPHA_MEGADRIVE
        if (auto* routing = Alpha::Engine::PlayerRouting::current(); routing && routing->binding(0).pad < 0) return {};
#endif
        auto& pad = pads_[0];
        pad.sample(0);
        return pad.keys;
    }
#endif
    Status sample(Runtime& runtime, auto consume) {
#if ALPHA_PLAY_MODULE && !ALPHA_PS1 && !ALPHA_MEGADRIVE
        if (auto* routing = Alpha::Engine::PlayerRouting::current()) {
            auto result = consume([&](unsigned port) -> GameInput {
                const auto route = routing->binding(port);
                if (route.remote) return routing->read(port).keys;
                GameInput keys{};
                auto merge = [&](GameInput input) {
                    keys.buttons |= input.buttons;
                    keys.pressed |= input.pressed;
                };
                if (route.keyboard >= 0) {
                    merge(runtime.input(unsigned(route.keyboard)));
                    if (!route.split) merge(runtime.input(1));
                }
#if ALPHA_GAMEPAD
                if (route.pad >= 0) {
                    auto& pad = pads_[unsigned(route.pad)];
                    if (!pad.sampled) pad.sample(unsigned(route.pad));
                    merge(pad.keys);
                }
#endif
                return keys;
            });
#if ALPHA_GAMEPAD
            for (auto& [port, pad] : pads_) pad.sampled = false;
#endif
            return result;
        }
#endif
#if ALPHA_GAMEPAD && !ALPHA_PS1
        auto result = consume([&](unsigned port) {
            auto keys = runtime.input(port);
            auto& pad = pads_[port];
            if (!pad.sampled) pad.sample(port);
            keys.buttons |= pad.keys.buttons;
            keys.pressed |= pad.keys.pressed;
            return keys;
        });
        for (auto it = pads_.begin(); it != pads_.end();) {
            if (!it->second.sampled) it = pads_.erase(it);
            else {
                it->second.sampled = false;
                ++it;
            }
        }
        return result;
#else
        return consume([&](unsigned port) { return runtime.input(port); });
#endif
    }
    Status read(Runtime& runtime, Scenes& scenes, LevelInputSystem::Resource& frame) {
        return sample(runtime, [&](auto input) {
            return LevelInputSystem::sample(runtime, scenes, source(input), frame);
        });
    }
    static LevelInputSource source(auto& input) {
        using Input = std::remove_reference_t<decltype(input)>;
        return {const_cast<void*>(static_cast<const void*>(&input)), [](void* context, unsigned port) {
            return (*static_cast<Input*>(context))(port);
        }};
    }
};

template<class Registry>
class LevelSchedule {
    static_assert(Registry::template accepts<Scenes, LevelInputSource>);
    typename Registry::Pipeline systems_;
    [[no_unique_address]] LevelDevices devices_;
    using Status = Alpha::Engine::Status;
    using Runtime = Alpha::Engine::Runtime;
public:
#if !ALPHA_PS1 && (ALPHA_EDITOR || ALPHA_PLAY_MODULE)
    auto& debugSystems() noexcept { return systems_; }
#endif
    Status start(Runtime& runtime, Scenes& scenes) {
        systems_.bind(scenes);
        if (auto result = scenes.start(runtime); !result) return result;
        return systems_.sync(runtime, scenes);
    }
    Status paint(Runtime& runtime, Scenes& scenes) {
        return systems_.paint(runtime, scenes);
    }
    Status read(Runtime& runtime, Scenes& scenes, LevelInputSystem::Resource& frame) {
        return devices_.read(runtime, scenes, frame);
    }
#if ALPHA_GAMEPAD && !ALPHA_PS1
    auto samplePrimaryPad() { return devices_.samplePrimaryPad(); }
#endif
    Status update(Runtime& runtime, Scenes& scenes, float dt) {
        return devices_.sample(runtime, [&](auto input) { return update(runtime, scenes, dt, input); });
    }
    Status update(Runtime& runtime, Scenes& scenes, float dt, auto&& input) {
        auto source = LevelDevices::source(input);
        if (auto result = systems_.sync(runtime, scenes); !result) return result;
        return systems_.update(runtime, scenes, dt, source);
    }
};
using LevelControls = LevelSchedule<LevelControlSystems>;
template<class Systems>
using StarterSchedule = LevelSchedule<WithLevelControls<typename Systems::template Prepend<
    Alpha::Engine::Game::SceneStep<Scenes, void, LevelInputSource>>>>;
}
