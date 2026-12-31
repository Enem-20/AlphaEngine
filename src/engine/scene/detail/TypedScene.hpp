#pragma once

#include <Alpha/Engine/FixedSceneSave.hpp>
#include <Alpha/Engine/GameSlot.hpp>
#include <cstddef>

namespace Alpha::Engine::detail {

template<class Policy, class... Components>
class TypedScene {
public:
    using Scene = BasicScene<Policy, Transform, Components...>;
    using Object = typename Scene::Object;

    [[nodiscard]] Result<Object*> createObject() {
        auto* object = scene_.createObject();
        if (!object) return fail("Scene capacity exceeded");
        return object;
    }

    Object* findObject(unsigned id) { return scene_.findObject(id); }
    Scene& scene() { return scene_; }
    const Scene& scene() const { return scene_; }

    [[nodiscard]] Status destroyObject(unsigned id) {
        auto* object = findObject(id);
        if (!object) return fail("Unknown object");
        if (auto status = visit(*object, {}, 0, true); !status) return status;
        if (!scene_.destroyObject(*object)) return fail("Object already destroyed");
        return {};
    }

    template<class Scheduler>
    [[nodiscard]] Status tick(float dt, GameInput input, Scheduler& jobs) {
#if ALPHA_MEGADRIVE
        // On the 68000 compare nonnegative IEEE-754 encodings directly.
        // Accept both signed zeros and avoid linking software float helpers.
        const auto bits = __builtin_bit_cast(unsigned, dt);
        if (bits > __builtin_bit_cast(unsigned, 3.4e38f) && bits != 0x80000000u)
            return fail("Invalid delta time");
#else
        if (!(dt >= 0 && dt <= 3.4e38f)) return fail("Invalid delta time");
#endif
        return jobs.parallelFor(scene_.extent(), [&](std::size_t index) -> Status {
            auto* object = scene_.objectAt(index);
            if (!object) return {};
            return visit(*object, input, dt, false);
        });
    }

    [[nodiscard]] Status shutdown() {
        Status status;
        scene_.eachObject([&](Object& object) {
            if (status) status = visit(object, {}, 0, true);
        });
        return status;
    }

    template<class... T>
    [[nodiscard]] Result<unsigned> saveGame(void* data, unsigned size, const T&... progress) const {
        return saveFixedScene(scene_, data, size, progress...);
    }
    template<class... T>
    [[nodiscard]] Status loadGame(const void* data, unsigned size, T&... progress) {
        return loadFixedScene(scene_, data, size, progress...);
    }
    template<unsigned Legacy = 0, class... T>
    [[nodiscard]] Status saveSlot(const char* name, const T&... progress) const {
        return GameSlot::encode(name, [&](void* data, unsigned capacity) {
            return saveFixedScene<Legacy>(scene_, data, capacity, progress...);
        });
    }
    template<unsigned Legacy = 0, class... T>
    [[nodiscard]] Status loadSlot(const char* name, T&... progress) {
        return GameSlot::decode(name, [&](const void* data, unsigned size) {
            return loadFixedScene<Legacy>(scene_, data, size, progress...);
        });
    }
private:
    Scene scene_;
    enum Phase : unsigned char { Fresh = 1, Awake, Enabled, Running, Paused };

    template<class T>
    static Status dispatch(Object& object, FixedScriptContext& context, float dt, bool destroy) {
        if constexpr (FixedScript<T>) {
            auto* script = object.template getComponent<T>();
            if (!script) return {};
            auto& phase = object.template phase<T>();
            auto step = [&](Event event, Phase next) -> Status {
                auto result = fixedEvent(event, *script, context, dt);
                if (result) phase = next;
                return result;
            };
            if (!object.active() || destroy) {
                if (phase == Running || phase == Enabled) {
                    if (auto status = step(Event::OnDisable, phase == Running ? Paused : Awake); !status) return status;
                }
                if (destroy && phase != Fresh) return step(Event::OnDestroy, Fresh);
                return {};
            }
            if (phase == Fresh) {
                if (auto status = step(Event::Awake, Awake); !status) return status;
            }
            if (phase == Awake || phase == Paused) {
                if (auto status = step(Event::OnEnable, phase == Paused ? Running : Enabled); !status) return status;
            }
            if (phase == Enabled) {
                if (auto status = step(Event::Start, Running); !status) return status;
            }
            return step(Event::Update, Running);
        }
        return {};
    }

#if ALPHA_MEGADRIVE
public:
    ScriptHost host{};
private:
    Status visit(Object& object, GameInput input, float dt, bool destroy) {
#else
    static Status visit(Object& object, GameInput input, float dt, bool destroy) {
#endif
        if (!object.template getComponent<Transform>()) return fail("Object lost its transform");
        FixedScriptContext context{object, input, static_cast<Components*>(nullptr)...};
        Status result;
#if ALPHA_MEGADRIVE
        context.bind(host);
#endif
        auto run = [&]<class T>() {
            if constexpr (FixedScript<T>) {
                if (result) result = dispatch<T>(object, context, dt, destroy);
            }
        };
        (run.template operator()<Components>(), ...);
        return result;
    }
};

}
