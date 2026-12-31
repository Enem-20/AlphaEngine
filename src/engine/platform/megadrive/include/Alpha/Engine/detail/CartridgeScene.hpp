#pragma once
#include <Alpha/Engine/detail/TypedScene.hpp>
#include <Alpha/Engine/detail/ObjectCreations.hpp>
#include <Alpha/Engine/SaveExtension.hpp>
#include <Alpha/Engine/Physics.hpp>

namespace Alpha::Engine::detail {
struct CartridgeTag {
    char text[16]{};
    bool persistent{};
    const char* sceneObjectName() const noexcept { return text; }
};

template<unsigned N, class... Components>
class CartridgeScene {
    using World = TypedScene<ScenePolicy<N, false, N>, CartridgeTag, Components...>;
    using Creations = ObjectCreations<unsigned, N>;
    using Object = typename World::Object;
    RuntimeAccess& access_;
    Creations creations_;
    unsigned revision_{1};
    bool dispatching_{};
public:
    using CreationScope = typename Creations::Scope;
    using Scene = typename World::Scene;
    World world;
    explicit CartridgeScene(GameDevice& device) : access_(device.access) {
        world.host = {320, 224, "", &device, &device.catalog};
    }
    Result<unsigned> revision() const { return revision_; }
    Result<unsigned long long> membershipRevision() const {
        return (static_cast<unsigned long long>(revision_) << 32) | world.scene().membershipRevision();
    }
    void changed() { ++revision_; }
    template<class... T> Status registerComponents() const {
        static_assert((Scene::template hasComponentType<T> && ...),
                      "Declare your components in CartridgeRuntime<Capacity, ...>");
        return access_.requireIdle();
    }
    template<class T> bool mayHaveComponent() const {
        if constexpr (!Scene::template hasComponentType<std::remove_cv_t<T>>) return false;
        else {
            bool found = false;
            world.scene().eachObject([&](const auto& object) {
                if (!found && object.template getComponent<std::remove_cv_t<T>>()) found = true;
            });
            return found;
        }
    }
    template<class... T, class F> void each(F&& visit) {
        static_assert(sizeof...(T) > 0);
        if (access_.ownerError()) return;
        world.scene().eachObject([&](Object& object) {
            if (!object.active() || creations_.hidden(object.id())) return;
            auto apply = [&](auto*... values) {
                if (!(values && ...)) return;
                if constexpr (requires { visit(object, static_cast<T&>(*values)...); })
                    visit(object, static_cast<T&>(*values)...);
                else visit(static_cast<T&>(*values)...);
            };
            apply(object.template getComponent<std::remove_cv_t<T>>()...);
        });
    }
    Object* findObject(unsigned id) {
        if (access_.ownerError() || creations_.hidden(id)) return nullptr;
        return world.findObject(id);
    }
    Result<Object*> createObject(const char* name, bool persistent = false) {
        if (auto error = access_.ownerError()) return fail(error);
        if (!name || std::strlen(name) >= sizeof(CartridgeTag::text)) return fail("Invalid object name");
        if (persistent && creations_.active()) return fail("Cannot persist objects during activation");
        auto spawn = [&]() -> Result<Object*> {
            auto created = world.createObject();
            if (!created) return fail(created.error());
            auto* tag = (*created)->template addComponent<CartridgeTag>();
            std::memcpy(tag->text, name, std::strlen(name) + 1);
            tag->persistent = persistent;
            return *created;
        };
        if (persistent) return spawn();
        return creations_.create(*this, spawn);
    }
    Status destroyObject(unsigned id) {
        if (!findObject(id) || dispatching_) return fail("Unknown object or lifecycle in progress");
        RuntimeAccess::Activation guard(access_);
        dispatching_ = true;
        auto s = world.destroyObject(id);
        dispatching_ = false;
        return s;
    }
    Status withObjectRollback(void* context, Status (*run)(void*), CreationScope scope) {
        if (auto s = access_.requireOwner(); !s) return s;
        RuntimeAccess::Activation guard(access_);
        auto status = creations_.run(*this, [&] { return run(context); }, scope);
        if (status && scope.previous) changed();
        return status;
    }
    auto ownObjects(typename Creations::Journal& journal, unsigned offset) {
        return creations_.own(journal, offset);
    }
    Status beginGameScope() { return access_.requireIdle(); }
    Status endGameScope() {
        if (auto s = access_.requireIdle(); !s) return s;
        Status result;
        world.scene().eachObject([&](Object& object) {
            const auto* tag = object.template getComponent<CartridgeTag>();
            if (result && (!tag || !tag->persistent)) result = destroyObject(object.id());
        });
        changed();
        return result;
    }
    Status advance(float dt, GameInput input, GameJobs& jobs) {
        if constexpr ((FixedScript<Components> || ...)) {
            dispatching_ = true;
            auto status = world.tick(dt, input, jobs);
            dispatching_ = false;
            return status;
        }
        return {};
    }
    void draw(RenderFrame& frame) {
        if constexpr (Scene::template hasComponentType<Sprite>) {
            each<Sprite>([&](const Sprite& s) { frame.sprite(s.x, s.y, s.attributes); });
        }
    }
};
}
