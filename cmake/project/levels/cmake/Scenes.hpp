#pragma once

#include <Alpha/Engine/Game.hpp>
#include <Alpha/Engine/ObjectRef.hpp>
#include "Geometry.hpp"
#if ALPHA_EDITOR || ALPHA_SCENE_NETWORK
#include "SceneNetwork.hpp"
#endif
#include <Alpha/Engine/SceneStorage.hpp>
#include <Alpha/Engine/SceneSelection.hpp>
#if !ALPHA_PS1 && !ALPHA_MEGADRIVE && (ALPHA_EDITOR || ALPHA_SCENE_SPLIT_SCREEN)
#include <Alpha/Engine/SplitScreen.hpp>
#endif
#if ALPHA_PHYSICS_2D || ALPHA_PHYSICS_3D
#include <Alpha/Engine/PhysicsReplacement.hpp>
#endif
#include <cstring>
#include <utility>
#if __has_include(<WorldMembership.hpp>)
#include <WorldMembership.hpp>
#endif
#if ALPHA_EDITOR
#include <vector>
#else
#include <LevelLayout.hpp>
#endif

#if ALPHA_SCENE_SCREENS || (defined(ALPHA_SCREEN_PATH) && ALPHA_PLAY_MODULE)
#include <Alpha/Engine/LuaUI.hpp>
#if !ALPHA_PS1
#include <Alpha/Engine/JsonUI.hpp>
#endif
#include <memory>
#include <vector>
#if ALPHA_EDITOR
#include <Alpha/Engine/SaveFile.hpp>
#if ALPHA_PLAY_MODULE
#include <Alpha/Engine/LiveScreen.hpp>
#endif
#endif
#define ALPHA_SCENE_UI 1
#endif

#include "ScenePresentation.hpp"

namespace Gameplay {

class Scenes {
    using Runtime = Alpha::Engine::Runtime;
    using Status = Alpha::Engine::Status;
    using Id = decltype(std::declval<Alpha::Engine::GameObject&>().id());
#if ALPHA_SCENE_UI
    struct Screens {
        struct Screen {
            Id owner;
#if ALPHA_PLAY_MODULE && ALPHA_EDITOR
            Alpha::Engine::UI::LiveScreen live;
#else
            std::unique_ptr<Alpha::Engine::UI::LuaScreen> script;
#if !ALPHA_PS1
            std::unique_ptr<Alpha::Engine::UI::JsonScreen> layout;
#endif
#endif
        };
        std::vector<Screen> screens;
        Status mount(Runtime& runtime, Id owner, const Layout::Component& component) {
            auto name = component.name();
#if ALPHA_EDITOR
            auto path = std::filesystem::path(ALPHA_SCREEN_PATH).parent_path() / "ui" / (name + 3);
            auto source = Alpha::Engine::readDocumentFile(path);
            if (!source)
                return Alpha::Engine::fail(source.error());
            const std::string_view code(*source);
#else
            const char* source = nullptr;
            for (const auto& item : Layout::screenSources)
                if (!std::strcmp(item.name, name))
                    source = item.source;
            if (!source)
                return Alpha::Engine::fail("Missing UI component");
            const std::string_view code(source);
#endif
#if ALPHA_PLAY_MODULE && ALPHA_EDITOR
            Screen screen{owner, Alpha::Engine::UI::LiveScreen{std::string("src/ui/") + (name + 3), component.surface()}};
            if (auto result = screen.live.open(runtime.ui(), code); !result) return result;
#else
            Screen screen{owner, {}};
#if !ALPHA_PS1
            if (std::string_view(name).ends_with(".json")) {
                screen.layout = std::make_unique<Alpha::Engine::UI::JsonScreen>(runtime.ui());
                if (auto result = screen.layout->setMaterial(component.surface()); !result) return result;
                if (auto result = screen.layout->open(code); !result) return result;
            } else
#endif
            {
                screen.script = std::make_unique<Alpha::Engine::UI::LuaScreen>(runtime.ui());
                if (auto result = screen.script->setMaterial(component.surface()); !result) return result;
#if ALPHA_PS1
                if (auto result = screen.script->open(code.data(), unsigned(code.size())); !result) return result;
#else
                if (auto result = screen.script->open(code.data(), unsigned(code.size()), {"src/ui/", name + 3}); !result) return result;
#endif
            }
#endif
            screens.push_back(std::move(screen));
            return {};
        }
        Status updateScreens(Runtime& runtime, float dt) {
            for (auto it = screens.begin(); it != screens.end();) {
                if (!runtime.findObject(it->owner)) {
                    it = screens.erase(it);
                    continue;
                }
#if ALPHA_PLAY_MODULE && ALPHA_EDITOR
                if (auto status = it->live.update(dt); !status) return status;
#else
                if (it->script) {
                    if (auto status = it->script->update(dt); !status) return status;
                }
#endif
                ++it;
            }
            return {};
        }
    };
#endif
    struct Instance {
        Runtime::CreationScope::Storage created;
        Alpha::Engine::UI::GameCanvas::Journal widgets;
#if ALPHA_EDITOR || ALPHA_SCENE_NETWORK
        Layout::SceneNetwork network;
        Layout::ReplicaLayout replicas;
        struct ReplicaHooks {
            using Object = Alpha::Engine::GameObject;
            Instance& scene;
            Runtime& runtime;
            const Layout::Level& level;
            unsigned& revision;
            Status attach(Object&, Object* parent, bool restoring);
            Status created(Object& object, Object* parent) { return attach(object, parent, false); }
            Status restored(Object& object, Object* parent) { return attach(object, parent, true); }
            void removing(Object&);
            void sync(bool received) { scene.replicas.sync(runtime, received); }
            // Keep the indices of other live objects stable. Retire only
            // empty trailing entries after a rollback or removal.
            void trim() {
                auto& journal = scene.created;
                while (journal.count && !runtime.findObject(journal.ids[journal.count - 1])) --journal.count;
            }
        };
#if ALPHA_WORLD_OBJECTS
        bool rebindNetwork{};
#endif
#endif
        bool contains(Id id) const {
            for (unsigned i = 0; i < size; ++i)
                if (ids[i] == id) return true;
            return created.contains(id);
        }
        unsigned index{}, size{};
#if ALPHA_EDITOR
        std::vector<Id> ids;
#else
        Id ids[Layout::capacity]{};
#endif
#if ALPHA_EDITOR || ALPHA_SCENE_SPRITES
        float seconds{};
        bool sprites{};
#endif
        bool linked{};
#if !ALPHA_PS1 || ALPHA_SCENE_MIXED
        bool hasCanvas{};
#endif
        unsigned branchCount{};
#if ALPHA_EDITOR
        std::vector<Alpha::Engine::Transform> previous;
        std::vector<int> order, parents, branches;
#else
        Alpha::Engine::Transform previous[Layout::capacity]{};
        int order[Layout::capacity]{}, parents[Layout::capacity]{}, branches[Layout::capacity]{};
#endif
        bool sort() {
#if ALPHA_EDITOR
            std::vector<unsigned char> marks(size);
#else
            unsigned char marks[Layout::capacity]{};
#endif
            linked = false;
            for (unsigned i = 0; i < size; ++i)
                linked |= parents[i] >= 0;
            branchCount = 0;
            if (!linked) return true;
            if (!Layout::hierarchyOrder(int(size), [&](int i) { return parents[i]; }, marks, order))
                return false;
            for (unsigned i = 0; i < size; ++i) marks[i] = 0;
            for (unsigned i = 0; i < size; ++i) {
                int parent = parents[i];
                if (parent < 0 || marks[parent]) continue;
                marks[parent] = 1;
                branches[branchCount++] = parent;
            }
            return true;
        }
        bool connect(const Layout::Level& level) {
#if !ALPHA_PS1 || ALPHA_SCENE_MIXED
            hasCanvas = false;
#endif
#if ALPHA_EDITOR
            previous.resize(size);
            order.resize(size);
            parents.resize(size);
            branches.resize(size);
#endif
            for (unsigned i = 0; i < size; ++i) {
#if !ALPHA_PS1 || ALPHA_SCENE_MIXED
                hasCanvas |= level.objects[i].role == Layout::Role::Rectangle;
#endif
                parents[i] = level.objects[i].parent;
                previous[i] = level.objects[i].transform();
            }
            return sort();
        }

#if ALPHA_SCENE_UI
        Screens ui;
#endif
        Status spawn(Runtime& runtime, const Layout::Placement& placement, unsigned slot = ~0u, bool defaults = true);

        Status clear(Runtime& runtime) {
            if (widgets.count)
                if (auto status = widgets.clear(runtime.ui()); !status) return status;
            if (auto status = created.clear(runtime); !status) return status;
            while (size) {
                const auto id = ids[size - 1];
                if (runtime.findObject(id)) {
                    if (auto result = runtime.destroyObject(id); !result)
                        return result;
                }
                --size;
            }
            return {};
        }
    } active_;
#if ALPHA_EDITOR || ALPHA_SCENE_NETWORK
    std::optional<Alpha::Engine::NetworkSession> networkOverride_;
    const Alpha::Engine::Net::SceneCredentials* credentials_{};
    Layout::PredictionSettings predictionSettings_{};
    Instance::ReplicaHooks replicaHooks(Runtime& runtime) {
        return {active_, runtime, levels_[active_.index], hierarchyRevision_};
    }
#if ALPHA_WORLD_OBJECTS
    void resetReplicaBindings() {
#if ALPHA_SCENE_UI
        std::erase_if(active_.ui.screens, [&](const auto& screen) {
            return active_.replicas.slot(screen.owner) != ~0u;
        });
#endif
        active_.replicas.clearInstances();
    }
#endif
#endif
    unsigned revision_{};
    bool loaded_{};
    unsigned hierarchyRevision_{};
    static constexpr unsigned selectionCapacity =
        Alpha::Engine::GameLimits::dynamic ? 0 : Alpha::Engine::GameLimits::objects;
public:
    Runtime::CreationScope activationScope() {
        return {&active_.created, retiring_, [](const void* source, Id id) {
            return static_cast<const Instance*>(source)->contains(id);
        }, active_.size};
    }
    struct BodyBudget {
        unsigned flat{}, solid{};
    };

    class Pending {
        Runtime& runtime_;
        const Instance& instance_;
#if ALPHA_WORLD_OBJECTS
        unsigned count_{};
        mutable unsigned logical_{}, slot_{};
#endif

    public:
        Pending(Runtime& runtime, const Instance& instance) : runtime_(runtime), instance_(instance) {
#if ALPHA_WORLD_OBJECTS
            for (unsigned i = 0; i < instance.size; ++i) count_ += bool(instance.ids[i]);
#endif
        }
#if ALPHA_WORLD_OBJECTS
        // Preparation sees a dense sequence of actual objects even when the
        // layout reserves holes for regions which haven't been read yet.
        unsigned size() const { return count_; }
        const Alpha::Engine::GameObject* object(unsigned index) const {
            if (index >= count_) return nullptr;
            if (index < logical_) logical_ = slot_ = 0;
            while (slot_ < instance_.size) {
                if (instance_.ids[slot_]) {
                    if (logical_ == index) return runtime_.findObject(instance_.ids[slot_]);
                    ++logical_;
                }
                ++slot_;
            }
            return nullptr;
        }
#else
        unsigned size() const { return instance_.size; }
        const Alpha::Engine::GameObject* object(unsigned index) const {
            return index < size() ? runtime_.findObject(instance_.ids[index]) : nullptr;
        }
#endif
    };

    template<Alpha::Engine::ComponentMatch Match, class... Components>
    using Selection = Alpha::Engine::SceneSelection<selectionCapacity, Match, Components...>;

private:
    Status (*prepare_)(const Pending&, BodyBudget&){};
    void* systems_{};
    Status (*activate_)(void*, Runtime&, Scenes&){};
    const Instance* retiring_{};
#if !ALPHA_PS1 && !ALPHA_MEGADRIVE && (ALPHA_EDITOR || ALPHA_SCENE_SPLIT_SCREEN)
    Selection<Alpha::Engine::ComponentMatch::All, Alpha::Engine::SplitScreen> splits_;
#endif
#if !ALPHA_PACKED_GAME || ALPHA_SCENE_ADAPTIVE_UPDATE
    mutable Selection<Alpha::Engine::ComponentMatch::All, Alpha::Engine::Camera3D> cameras_;
#endif
    class Motion {
        Selection<Alpha::Engine::ComponentMatch::Any, Components::Spin, Components::Velocity> selection_;
    public:
        template<class HandlesVelocity>
        Status update(Scenes& scene, Runtime& runtime, float dt, HandlesVelocity& handles) {
            using namespace Alpha::Engine;
            if (!runtime.mayHaveComponent<Components::Spin>() && !runtime.mayHaveComponent<Components::Velocity>())
                return {};
            auto advance = [dt](Vec3& v, const auto& speed) {
                v.x += speed.x * dt;
                v.y += speed.y * dt;
                v.z += speed.z * dt;
            };
            return selection_.each(scene, runtime, [&](unsigned, GameObject& obj) {
                if (auto* spin = obj.getComponent<Components::Spin>())
                    advance(obj.transform().rotation, *spin);
                auto* speed = obj.getComponent<Components::Velocity>();
                if (!speed) return;
                if constexpr (!std::is_same_v<HandlesVelocity, std::nullptr_t>)
                    if (handles(obj)) return;
#if ALPHA_PORTABLE_2D
                if (obj.getComponent<Components::RigidBody2D>()) return;
#endif
#if ALPHA_PORTABLE_3D
                if (obj.getComponent<Components::RigidBody3D>()) return;
#endif
                advance(obj.transform().position, *speed);
            });
        }
    } motion_;


#if ALPHA_EDITOR
    const Layout::Level* levels_{};
    unsigned count_{}, first_{};
#else
    static constexpr auto levels_ = Layout::levels;
    static constexpr unsigned count_ = Layout::count, first_ = 0;
#endif

  public:
#if ALPHA_PS1 && ALPHA_PACKED_GAME
    static consteval bool startupContains(std::string_view type) { return Layout::startupContains(type); }
#endif
    void prepareWith(Status (*validate)(const Pending&, BodyBudget&)) { prepare_ = validate; }
    template<class Pipeline>
    void bindSystems(Pipeline& systems) {
        systems_ = &systems;
        activate_ = [](void* context, Runtime& runtime, Scenes& scenes) {
            return static_cast<Pipeline*>(context)->activate(runtime, scenes);
        };
    }
    bool loaded() const { return loaded_; }
    [[nodiscard]] auto objectScope(Runtime& runtime) { return runtime.ownObjects(active_.created, active_.size); }
    [[nodiscard]] Alpha::Engine::Result<Alpha::Engine::GameObject*> spawn(Runtime& runtime, const char* name) {
        if (!loaded_ || !name) return Alpha::Engine::fail("Cannot spawn without a loaded scene and object name");
        auto owner = objectScope(runtime);
        return runtime.createObject(name);
    }

    void abortActivation(Runtime& runtime) {
        loaded_ = false;
        ++revision_;
        (void)active_.clear(runtime);
        active_ = {};
#if ALPHA_PHYSICS_2D || ALPHA_PHYSICS_3D
        physics.reset();
#endif
    }

#if ALPHA_EDITOR
    void source(const Layout::Level* levels, unsigned count, unsigned first) {
        levels_ = levels;
        count_ = count;
        first_ = first;
    }
#endif
#if ALPHA_PS1
    using Storage = Alpha::Engine::Levels::SceneStorage<Layout::componentCapacity>;
#else
    using Storage = Alpha::Engine::Levels::SceneStorage;
#endif
    Layout::View view;
#if !ALPHA_PS1 && !ALPHA_MEGADRIVE && (ALPHA_EDITOR || ALPHA_SCENE_SPLIT_SCREEN)
    // Valid during a split draw only. No camera object or player is moved.
    int viewPlayer{-1}, viewCamera{-1};
    Alpha::Engine::Result<const Alpha::Engine::SplitScreen*> splitScreen(Runtime& runtime) {
        using Alpha::Engine::SplitScreen;
        if (!runtime.mayHaveComponent<SplitScreen>()) return nullptr;
        const SplitScreen* result{};
        auto select = [&](unsigned, Alpha::Engine::GameObject& object) -> Status {
            const auto* settings = object.getComponent<SplitScreen>();
            if (!settings->enabled) return {};
            if (result) return Alpha::Engine::fail("Only one SplitScreen can be active in a scene");
            result = settings;
            return {};
        };
        if (auto s = splits_.each(*this, runtime, select); !s) return Alpha::Engine::fail(s.error());
        return result;
    }
#endif
    const Layout::Level& currentLevel() const { return levels_[active_.index]; }
#if ALPHA_EDITOR || ALPHA_SCENE_NETWORK
    // Applies to the next load and only to scenes that declare NetworkSession.
    void networkOverride(std::optional<Alpha::Engine::NetworkSession> settings) { networkOverride_ = settings; }
    // Borrowed for future activations, including save restoration. Clear the
    // pointer before destroying the credentials. Keys never enter scene data.
    void networkCredentials(const Alpha::Engine::Net::SceneCredentials* value) { credentials_ = value; }
#if ALPHA_PLAY_MODULE
    void networkHost(bool host) { predictionSettings_.host = host; }
#endif
    // The schema tag identifies deterministic gameplay behaviour at both
    // ends. A zero tag and null step restore the default movement model.
    [[nodiscard]] Status networkSimulation(unsigned schemaTag, Alpha::Engine::Net::PredictionStep step) {
        if (bool(schemaTag) != bool(step)) return Alpha::Engine::fail("Prediction requires a step and schema tag");
        predictionSettings_.schema = schemaTag;
        predictionSettings_.step = step;
        return {};
    }
    const auto& network() const { return active_.network.session(); }
    [[nodiscard]] Status networkInput(Alpha::Engine::Vec3 axes) { return active_.network.input(axes); }
    [[nodiscard]] Status networkInput(unsigned networkId, Alpha::Engine::Vec3 axes) {
        return active_.network.input(networkId, axes);
    }
    [[nodiscard]] Alpha::Engine::Result<Alpha::Engine::GameObject*> spawnReplica(Runtime& runtime, unsigned prefabId) {
        if (!loaded_) return Alpha::Engine::fail("Cannot spawn a replica without a loaded scene");
        auto owner = objectScope(runtime);
        auto hooks = replicaHooks(runtime);
        auto result = active_.network.spawn(runtime, prefabId, hooks);
        if (!result) hooks.trim();
        return result;
    }
    [[nodiscard]] Status despawnReplica(Runtime& runtime, unsigned networkId) {
        if (!loaded_) return Alpha::Engine::fail("Cannot despawn a replica without a loaded scene");
        auto hooks = replicaHooks(runtime);
        auto result = active_.network.despawn(runtime, networkId, hooks);
        hooks.trim();
        return result;
    }
    Alpha::Engine::GameObject* replica(Runtime& runtime, unsigned networkId) {
        return active_.network.find(runtime, networkId);
    }
    Alpha::Engine::GameObject* replica(Runtime& runtime, unsigned memberId, unsigned templateId) {
        return active_.network.find(runtime, memberId, templateId);
    }
    Status updateNetwork(Runtime& runtime) {
#if ALPHA_WORLD_OBJECTS
        if (active_.rebindNetwork) {
            Layout::SceneNetwork replacement;
            if (auto s = replacement.prepare(runtime, currentLevel(), {std::data(active_.ids), active_.size},
                                             active_.network, networkOverride_, credentials_,
                                             active_.replicas, predictionSettings_); !s)
                return s;
            if (auto s = replacement.restore(runtime, {active_.created.ids.data(), active_.created.count},
                                             replicaHooks(runtime)); !s) {
                resetReplicaBindings();
                return s;
            }
            active_.network = std::move(replacement);
            active_.rebindNetwork = false;
        }
#endif
        if (!active_.network.session().active()) return {};
        // A first snapshot or a late join may instantiate replicas. Register
        // them with the scene's normal ECS, draw, rollback and unload paths.
        auto owner = objectScope(runtime);
        const auto previous = hierarchyRevision_;
        auto hooks = replicaHooks(runtime);
        auto result = active_.network.update(runtime, hooks);
        if (previous != hierarchyRevision_) hooks.trim();
        return result;
    }
#endif
#if ALPHA_WORLD_OBJECTS
    // Session state outlives the per-level system pipeline, including its
    // transactional replacement during activation.
    Alpha::Engine::WorldSession<Runtime, Scenes, Worlds::streamAssets> world;

    auto worldLevels() const { return std::span<const Layout::Level>{levels_, count_}; }
private:
    Alpha::Engine::WorldLevelStage<Instance> preparedLevel_;
public:
    Status stageWorldLevel(Runtime& runtime, unsigned index, std::span<const Id> ids) {
        if (preparedLevel_.get() || retiring_ || index >= count_ || ids.size() < levels_[index].count)
            return Alpha::Engine::fail("Invalid scene change during restore");
        auto* staged = preparedLevel_.create();
        if (!staged) return Alpha::Engine::fail("Insufficient memory to stage saved scene");
        auto& next = *staged;
        const auto& level = levels_[index];
        next.index = index;
        next.size = level.count;
#if ALPHA_EDITOR
        next.ids.resize(next.size);
#endif
        if (!next.connect(level) || !next.created.ids.ensure(unsigned(ids.size()) - next.size))
            return Alpha::Engine::fail("Cannot prepare the saved hierarchy");
#if ALPHA_EDITOR || ALPHA_SCENE_NETWORK
        if (auto s = next.replicas.describe(level); !s) return s;
#endif
#if ALPHA_EDITOR || ALPHA_SCENE_SPRITES
        for (unsigned i = 0; i < next.size; ++i) next.sprites |= level.objects[i].clip != nullptr;
#endif
#if ALPHA_SCENE_UI
        // Hide the old screen namespace during mounting. A failing component
        // cannot leave a partially published layout or mutate an old widget.
        Alpha::Engine::UI::GameCanvas::Journal mounts;
        return runtime.ui().withRollback(mounts, [&]() -> Status {
            for (unsigned i = 0; i < next.size; ++i) {
                if (!ids[i]) continue;
#if ALPHA_EDITOR || ALPHA_SCENE_NETWORK
                if (next.replicas.prototype(i)) continue;
#endif
                const auto& placement = level.objects[i];
                for (unsigned j = 0; j < placement.componentCount; ++j) {
                    const auto& part = placement.components[j];
                    if (std::strncmp(part.name(), "UI/", 3)) continue;
                    if (auto s = next.ui.mount(runtime, ids[i], part); !s) return s;
                }
            }
            return {};
        });
#else
        return {};
#endif
    }
    void finishWorldLevel(Runtime& runtime, bool commit) {
        if (!preparedLevel_.get()) return;
        if (commit) {
            // The runtime has already replaced the entire ECS. Old handles
            // cannot be destroyed here as their IDs may have been reused.
            if (active_.widgets.count) (void)active_.widgets.clear(runtime.ui());
            active_ = std::move(*preparedLevel_.get());
#if ALPHA_PHYSICS_2D || ALPHA_PHYSICS_3D
            physics.reset();
#endif
            ++revision_;
            loaded_ = true;
        }
        preparedLevel_.reset();
    }

    bool reserveWorldHandles(unsigned count) {
        if (count < active_.size) return false;
        if constexpr (!Alpha::Engine::GameLimits::dynamic)
            if (count > Alpha::Engine::GameLimits::objects) return false;
        return active_.created.ids.ensure(count - active_.size);
    }
    void bindWorldHandles(Runtime& runtime, std::span<const Id> ids) {
#if ALPHA_EDITOR || ALPHA_SCENE_NETWORK
        // A restore replaces runtime handles even when the level stays the same.
        resetReplicaBindings();
        active_.rebindNetwork = true;
#endif
        for (unsigned i = 0; i < active_.size; ++i) {
            active_.ids[i] = ids[i];
            restoredWorld(runtime, i);
        }
        active_.created.count = unsigned(ids.size()) - active_.size;
        for (unsigned i = 0; i < active_.created.count; ++i)
            active_.created.ids[i] = ids[active_.size + i];
        ++hierarchyRevision_;
    }

#endif
#if !ALPHA_PS1 || ALPHA_SCENE_WORLD || ALPHA_SCENE_ADVANCED_PHYSICS || ALPHA_SCENE_CAMERA_RIG || ALPHA_SCENE_OBJECT_REFS
    // Source IDs and slots survive eviction. Runtime handles never alias a new incarnation.
    unsigned sourceId(unsigned index) const {
        if (index >= active_.size) return 0;
        const auto* ids = currentLevel().sourceIds;
        return ids ? ids[index] : 0;
    }
    Alpha::Engine::GameObject* bySourceId(Runtime& runtime, unsigned id) const {
        if (!id || !active_.size) return nullptr;
        const auto slot = currentLevel().sourceSlot(id);
        return slot < active_.size ? object(runtime, slot) : nullptr;
    }
    Alpha::Engine::GameObject* object(Runtime& runtime, Alpha::Engine::ObjectRef reference) const {
        return bySourceId(runtime, reference.id);
    }
#endif
    Alpha::Engine::GameObject* object(Runtime& runtime, Alpha::Engine::StaticObjectRef reference) const {
#if ALPHA_EDITOR
        if (!loaded_ || !reference || reference.scene != currentLevel().name) return nullptr;
        return bySourceId(runtime, reference.id);
#else
        // Do not fall through to the dynamic object range. A destroyed slot
        // must go through the same generation check as a runtime lookup.
        if (!loaded_ || reference.scene != active_.index || reference.slot >= active_.size) return nullptr;
        return runtime.findObject(active_.ids[reference.slot]);
#endif
    }
#if ALPHA_WORLD_OBJECTS
    Status spawnWorld(Runtime& runtime, unsigned slot, bool defaults) {
        if (slot >= active_.size || active_.ids[slot]) return Alpha::Engine::fail("Invalid world spawn slot");
        auto result = active_.spawn(runtime, currentLevel().objects[slot], slot, defaults);
        if (result) active_.previous[slot] = object(runtime, slot)->transform();
        return result;
    }
    Status releaseWorld(Runtime& runtime, unsigned slot) {
        if (slot >= active_.size) return Alpha::Engine::fail("Invalid world release slot");
        if (auto id = active_.ids[slot]; id && runtime.findObject(id))
            if (auto s = runtime.destroyObject(id); !s) return s;
        active_.ids[slot] = {};
        return {};
    }
    void restoredWorld(Runtime& runtime, unsigned slot) {
        if (auto* restored = object(runtime, slot)) active_.previous[slot] = restored->transform();
    }
#endif
#if ALPHA_EDITOR || ALPHA_SCENE_SPRITES
    const Layout::SpriteClip* spriteClip(unsigned i) const {
#if ALPHA_EDITOR || ALPHA_SCENE_NETWORK
        if (i >= active_.size && i < objectCount())
            i = active_.replicas.slot(active_.created.ids[i - active_.size]);
#endif
        return i<active_.size ? levels_[index()].objects[i].clip : nullptr;
    }
#endif
#if ALPHA_PHYSICS_2D || ALPHA_PHYSICS_3D
    using ScenePhysics = Alpha::Engine::Physics::ScenePhysics;
    using BodySpace = Alpha::Engine::Physics::BodySpace;
    static constexpr BodySpace bodySpace(Layout::Role role) {
        if (role == Layout::Role::Camera) return BodySpace::None;
        return Layout::canvasSpace(role) ? BodySpace::Flat : BodySpace::Solid;
    }
    ScenePhysics physics;
    float pixelsPerUnit{16};
#if ALPHA_SCENE_FIXED_HZ
    static constexpr float physicsStep = 1.f / ALPHA_SCENE_FIXED_HZ;
#else
    static constexpr float physicsStep = 1.f / 60;
#endif
    Status simulate(Runtime& runtime, float dt, auto&& before, float step = physicsStep) {
        auto find = [&](unsigned i) { return object(runtime, i); };
        const auto membership = runtime.membershipRevision();
        if (!membership) return Alpha::Engine::fail(membership.error());
        auto space = [&](unsigned i) {
            return i < active_.size ? bodySpace(currentLevel().objects[i].role) : BodySpace::Automatic;
        };
        if (!physics.reconcile(*membership, objectCount(), find, space, revision_))
            return Alpha::Engine::fail("Cannot register scene rigid bodies");
#if !ALPHA_PS1 || ALPHA_SCENE_ADVANCED_PHYSICS
        std::span<const unsigned> ids;
        if (active_.size && currentLevel().sourceIds) ids = {currentLevel().sourceIds, active_.size};
        return physics.simulate(dt, objectCount(), find, before, runtime, step, pixelsPerUnit, ids, space,
                                [&](unsigned id) { return currentLevel().sourceSlot(id); });
#else
        physics.advance(dt, find, before, step);
        return {};
#endif
    }
#endif
    unsigned revision() const { return revision_; }
    unsigned hierarchyRevision() const { return hierarchyRevision_; }
    unsigned objectCount() const { return active_.size + active_.created.count; }
    template<class... Components, class F>
    Status each(Runtime& runtime, F&& visit) const {
        const auto revision = revision_;
        const auto count = objectCount();
        for (unsigned i = 0; i < count; ++i) {
            auto* obj = object(runtime, i);
            if (!obj || !obj->active()) continue;
            auto match = [&](auto*... values) -> Status {
                if ((... && (values != nullptr))) return visit(i, *obj, *values...);
                return {};
            };
            auto result = match(obj->template getComponent<Components>()...);
            if (!result || revision != revision_) return result;
        }
        return {};
    }
    unsigned index() const { return active_.index; }
    unsigned count() const { return count_; }
    Alpha::Engine::GameObject* object(Runtime& runtime, unsigned index) const {
        if (index < active_.size) return runtime.findObject(active_.ids[index]);
        index -= active_.size;
        return index < active_.created.count ? runtime.findObject(active_.created.ids[index]) : nullptr;
    }
    int parent(unsigned child) const {
        if (child < active_.size) return active_.parents[child];
#if ALPHA_EDITOR || ALPHA_SCENE_NETWORK
        return active_.replicas.parent(child - active_.size, active_.created, active_.size);
#else
        return -1;
#endif
    }
    bool setParent(Runtime& runtime, unsigned child, int parentIndex) {
        if (child >= active_.size || parentIndex < -1 || parentIndex >= int(active_.size))
            return false;
        for (int i = parentIndex; i >= 0; i = active_.parents[i])
            if (i == int(child))
                return false;
        sync(runtime);
        if (parentIndex >= 0)
            if (auto* owner = object(runtime, parentIndex))
                active_.previous[parentIndex] = owner->transform();
        ++hierarchyRevision_;
        active_.parents[child] = parentIndex;
        return active_.sort();
    }
    void sync(Runtime& runtime) {
#if ALPHA_EDITOR || ALPHA_SCENE_NETWORK
        active_.replicas.sync(runtime);
#endif
        if (!active_.linked)
            return;
        bool changed = false;
        for (unsigned i = 0; i < active_.branchCount; ++i) {
            auto index = active_.branches[i];
#if ALPHA_WORLD_OBJECTS
            if (!active_.ids[index]) continue;
#endif
            auto* parent = object(runtime, index);
            if (!parent || !Layout::same(active_.previous[index], parent->transform())) {
                changed = true;
                break;
            }
        }
        if (!changed) return;
        for (unsigned n = 0; n < active_.size; ++n) {
            int i = active_.order[n], p = active_.parents[i];
            if (p < 0)
                continue;
#if !ALPHA_PS1 || ALPHA_SCENE_MIXED
            if (Layout::canvasSpace(currentLevel().objects[i].role) != Layout::canvasSpace(currentLevel().objects[p].role))
                continue;
#endif
            auto* owner = object(runtime, p);
            if (!owner) {
#if ALPHA_WORLD_OBJECTS
                if (!active_.ids[p]) continue;
#endif
                ++hierarchyRevision_;
                active_.parents[i] = -1;
                continue;
            }
            const auto& before = active_.previous[p];
            const auto& after = owner->transform();
            if (Layout::same(before, after))
                continue;
            if (auto* child = object(runtime, i)) {
#if ALPHA_PHYSICS_3D && (ALPHA_EDITOR || ALPHA_SCENE_VEHICLES || ALPHA_SCENE_RAGDOLLS || ALPHA_SCENE_FRACTURES)
                if (Alpha::Engine::Physics::SceneEffects::ownsTransform(*child)) continue;
#endif
                Layout::follow(child->transform(), before, after);
            }
        }
        for (unsigned i = 0; i < active_.branchCount; ++i) {
            auto index = active_.branches[i];
            if (auto* item = object(runtime, index)) active_.previous[index] = item->transform();
        }
    }
    static Layout::View drawable(const auto& window) { return ScenePresentation::drawable(window); }
    Status fitCanvas(Runtime& runtime) {
        if (!count_) return Alpha::Engine::fail("No scenes loaded");
#if !ALPHA_PS1 || ALPHA_SCENE_MIXED
        const bool canvas = active_.hasCanvas;
#else
        constexpr bool canvas = false;
#endif
        return ScenePresentation::fitCanvas(runtime, view, currentLevel(), camera(runtime) < 0, canvas);
    }
    int camera(Runtime& runtime) const {
        if (!runtime.mayHaveComponent<Alpha::Engine::Camera3D>()) return -1;
        Layout::CameraSelection selected;
#if !ALPHA_PS1 || ALPHA_SCENE_VIEW_COMPONENTS
        Layout::CameraSelection fallback;
        auto consider = [&](unsigned i, const auto& obj, int priority) {
            const auto* view = obj.template getComponent<Alpha::Engine::CameraView>();
            (view && view->channel ? fallback : selected).consider(i, priority);
        };
        auto result = [&] { return selected.index >= 0 ? selected.index : fallback.index; };
#else
        auto consider = [&](unsigned i, const auto&, int priority) { selected.consider(i, priority); };
        auto result = [&] { return selected.index; };
#endif
#if !ALPHA_PACKED_GAME || ALPHA_SCENE_ADAPTIVE_UPDATE
        if (cameras_.each(*this, runtime, [&](unsigned i, Alpha::Engine::GameObject& obj) {
            consider(i, obj, obj.getComponent<Alpha::Engine::Camera3D>()->priority);
        })) return result();
#endif
        for (unsigned i = 0; i < objectCount(); ++i) {
            auto* candidate = object(runtime, i);
            if (!candidate || !candidate->active()) continue;
            if (auto* lens = candidate->getComponent<Alpha::Engine::Camera3D>())
                consider(i, *candidate, lens->priority);
        }
        return result();
    }
    Status draw(Runtime& runtime) const {
#if !ALPHA_PS1 && !ALPHA_MEGADRIVE && (ALPHA_EDITOR || ALPHA_SCENE_SPLIT_SCREEN)
        if (viewPlayer >= 0) {
            const auto* eye = viewCamera < 0 ? nullptr : object(runtime, unsigned(viewCamera));
            const int lens = eye && eye->getComponent<Alpha::Engine::Camera3D>() ? viewCamera : camera(runtime);
            return ScenePresentation::draw(runtime, *this, active_, lens, view);
        }
#endif
        return ScenePresentation::draw(runtime, *this, active_, camera(runtime), view);
    }
    Status drawWorld(Runtime& runtime, int selected, Layout::View viewport) const {
        return ScenePresentation::drawWorld(runtime, *this, selected, viewport);
    }
    Status start(Runtime& runtime) { return load(runtime, first_); }
    const char* name() const { return levels_[active_.index].name; }

private:
    Status stage(Runtime& runtime, const Layout::Level& level, Instance& next, BodyBudget& budget) const {
#if ALPHA_EDITOR || ALPHA_SCENE_NETWORK
        if (auto s = next.replicas.describe(level); !s) return s;
#endif
#if ALPHA_WORLD_OBJECTS
        Alpha::Engine::WorldMembership membership(Worlds::members(level.name));
        if (!membership.empty() && !level.sourceIds) return Alpha::Engine::fail("Missing world source IDs");
#endif
        for (unsigned i = 0; i < level.count; ++i) {
#if ALPHA_WORLD_OBJECTS
            if (!membership.empty() && membership.contains(level.sourceIds[i])) {
#if ALPHA_EDITOR
                next.ids.push_back({});
#endif
                ++next.size;
                continue;
            }
#endif
            if (auto result = next.spawn(runtime, level.objects[i]); !result) {
                return result;
            }
        }
        if (!next.connect(level)) {
            return Alpha::Engine::fail("Invalid scene hierarchy");
        }
#if ALPHA_EDITOR || ALPHA_SCENE_NETWORK
        if (auto s = next.network.prepare(runtime, level, {std::data(next.ids), next.size},
                                          active_.network, networkOverride_, credentials_,
                                          next.replicas, predictionSettings_); !s)
            return s;
#endif
        if (prepare_) return prepare_(Pending(runtime, next), budget);
        return {};
    }

#if ALPHA_PHYSICS_2D || ALPHA_PHYSICS_3D
    struct PhysicsActivation {
        Runtime& runtime;
        const Layout::Level& level;
        const Instance& next;
        float pixelsPerUnit;
#if ALPHA_PHYSICS_2D
        bool hasFlat = runtime.mayHaveComponent<Alpha::Engine::Physics::RigidBody2D>();
#else
        static constexpr bool hasFlat = false;
#endif
#if ALPHA_PHYSICS_3D
        bool hasSolid = runtime.mayHaveComponent<Alpha::Engine::Physics::RigidBody3D>();
#else
        static constexpr bool hasSolid = false;
#endif
        bool needsPhysics(Layout::Role role) const {
            return bodySpace(role) == BodySpace::Flat ? hasFlat : bodySpace(role) == BodySpace::Solid && hasSolid;
        }
        Status populate(ScenePhysics& target) const {
#if ALPHA_PHYSICS_2D
            target.pixelsPerUnit(pixelsPerUnit);
#endif
            for (unsigned i = 0; (hasFlat || hasSolid) && i < next.size; ++i) {
                const auto& placement = level.objects[i];
#if ALPHA_WORLD_OBJECTS
                if (!next.ids[i]) continue;
#endif
                if (!needsPhysics(placement.role)) continue;
                auto* item = runtime.findObject(next.ids[i]);
                if (!item || !target.append(i, *item, bodySpace(placement.role),
                                         placement.rectangle.width, placement.rectangle.height))
                    return Alpha::Engine::fail("Cannot prepare scene physics");
            }
            return {};
        }
        Status stage(Alpha::Engine::Physics::PhysicsReplacement& replacement, BodyBudget budget, bool retain) const {
            for (unsigned i = 0; (hasFlat || hasSolid) && i < next.size; ++i) {
                const auto role = level.objects[i].role;
#if ALPHA_WORLD_OBJECTS
                if (!next.ids[i]) continue;
#endif
                if (!needsPhysics(role)) continue;
                const auto* item = runtime.findObject(next.ids[i]);
                if (!item) {
                    return Alpha::Engine::fail("Missing scene object");
                }
#if ALPHA_PHYSICS_2D
                if (bodySpace(role) == BodySpace::Flat && item->getComponent<Alpha::Engine::Physics::RigidBody2D>())
                    ++budget.flat;
#endif
#if ALPHA_PHYSICS_3D
                if (bodySpace(role) == BodySpace::Solid && item->getComponent<Alpha::Engine::Physics::RigidBody3D>())
                    ++budget.solid;
#endif
            }
            return replacement.stage(budget.flat, budget.solid, retain, [&](ScenePhysics& target) {
                return populate(target);
            });
        }
    };
#endif

public:
    Status load(Runtime& runtime, unsigned index) {
        if (retiring_) return Alpha::Engine::fail("Scene changed during system startup");
#if ALPHA_WORLD_OBJECTS
        if (!world.accepts(runtime, *this)) return Alpha::Engine::fail("Scene belongs to a different runtime");
#endif
        if (index >= count_)
            return Alpha::Engine::fail("Unknown level");
        Instance next{};
        next.index = index;
        const auto& level = levels_[index];
        BodyBudget budget;
        if (auto result = stage(runtime, level, next, budget); !result) {
            (void)next.clear(runtime);
            return result;
        }
#if ALPHA_PHYSICS_2D || ALPHA_PHYSICS_3D
        PhysicsActivation plan{runtime, level, next, pixelsPerUnit};
        Alpha::Engine::Physics::PhysicsReplacement replacement(physics);
        if (auto result = plan.stage(replacement, budget, loaded_ && activate_); !result) {
            (void)next.clear(runtime);
            return result;
        }
#endif
#if ALPHA_WORLD_OBJECTS
        if (auto status = world.prepareTransition(runtime, *this, Worlds::catalog); !status) {
            (void)next.clear(runtime);
            return status;
        }
#endif
        const bool previous = loaded_;
        const auto oldView = view;
        std::swap(active_, next);
        ++revision_;
        loaded_ = true;
        if (activate_) {
            retiring_ = &next;
            auto result = runtime.ui().withRollback(active_.widgets, [&] {
                return activate_(systems_, runtime, *this);
            });
            retiring_ = nullptr;
            if (!result) {
                std::swap(active_, next);
                loaded_ = previous;
                view = oldView;
                --revision_;
#if ALPHA_WORLD_OBJECTS
                world.finishTransition(false);
#endif
#if ALPHA_PHYSICS_2D || ALPHA_PHYSICS_3D
                pixelsPerUnit = plan.pixelsPerUnit;
                replacement.rollback();
#endif
                (void)next.clear(runtime);
                return result;
            }
        }
#if ALPHA_PHYSICS_2D || ALPHA_PHYSICS_3D
        replacement.commit();
#endif
#if ALPHA_WORLD_OBJECTS
        world.finishTransition(true);
#endif
        return next.clear(runtime);
    }

    Status load(Runtime& runtime, const char* name) {
        if (name)
            for (unsigned i = 0; i < count_; ++i)
                if (!std::strcmp(name, levels_[i].name))
                    return load(runtime, i);
        return Alpha::Engine::fail("Unknown level");
    }

#if ALPHA_PLAY_MODULE && ALPHA_EDITOR && ALPHA_SCENE_UI
    Alpha::Engine::Result<unsigned> reloadUI(Runtime& runtime, std::string_view path, std::string_view source, float dt) {
        using Alpha::Engine::UI::LiveScreen;
        std::vector<LiveScreen*> targets;
        for (auto& screen : active_.ui.screens)
            if (screen.live.matches(path) && runtime.findObject(screen.owner)) targets.push_back(&screen.live);
        return LiveScreen::reload(runtime.ui(), targets, source, dt);
    }
#endif
    template<class HandlesVelocity = std::nullptr_t>
    Status updateSystems(Runtime& runtime, float dt, HandlesVelocity handles = nullptr) {
        using namespace Alpha::Engine;
        if (!loaded_)
            return fail("No scenes loaded");
#if ALPHA_SCENE_UI
#if ALPHA_EDITOR
        if (!active_.ui.screens.empty())
            runtime.ui().setViewport({view.x, view.y, int(view.width), int(view.height)});
#endif
        if (auto result = active_.ui.updateScreens(runtime, dt); !result)
            return result;
#endif
#if ALPHA_EDITOR || ALPHA_SCENE_SPRITES
        if (active_.sprites && dt > 0) active_.seconds += dt;
#endif
        return motion_.update(*this, runtime, dt, handles);
    }

    Status update(Runtime& runtime, float dt) {
        return updateSystems(runtime, dt);
    }
};

}
