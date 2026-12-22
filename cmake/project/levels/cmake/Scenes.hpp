#pragma once

#include <Alpha/Engine/Game.hpp>
#include "Geometry.hpp"
#include <Alpha/Engine/SceneStorage.hpp>
#include <Alpha/Engine/SceneSelection.hpp>
#if ALPHA_GAMEPAD && !ALPHA_PS1
#include <Alpha/Engine/Gamepad.hpp>
#include <map>
#endif
#if ALPHA_PHYSICS_2D || ALPHA_PHYSICS_3D
#include <Alpha/Engine/ScenePhysics.hpp>
#endif
#include <cstring>
#include <utility>
#if ALPHA_EDITOR
#include <vector>
#endif

#if ALPHA_SCENE_SCREENS || (defined(ALPHA_SCREEN_PATH) && ALPHA_PLAY_MODULE)
#include <Alpha/Engine/LuaUI.hpp>
#include <memory>
#include <vector>
#if ALPHA_EDITOR
#include <Alpha/Engine/SaveFile.hpp>
#endif
#define ALPHA_SCENE_UI 1
#endif

namespace Gameplay {
namespace Layout {

#if !ALPHA_EDITOR
#include <Levels.inc>
inline constexpr unsigned count = sizeof(levels) / sizeof(*levels);
#endif

}

class Scenes {
    using Runtime = Alpha::Engine::Runtime;
    using Status = Alpha::Engine::Status;
    using Id = decltype(std::declval<Alpha::Engine::GameObject&>().id());
    struct Instance {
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
#if ALPHA_EDITOR
            previous.resize(size);
            order.resize(size);
            parents.resize(size);
            branches.resize(size);
#endif
            for (unsigned i = 0; i < size; ++i) {
                parents[i] = level.objects[i].parent;
                previous[i] = level.objects[i].transform();
            }
            return sort();
        }

#if ALPHA_SCENE_UI
        struct Screen {
            Id owner;
            std::unique_ptr<Alpha::Engine::UI::LuaScreen> script;
        };
        std::vector<Screen> screens;
        Status mount(Runtime& runtime, Id owner, const Layout::Component& component) {
            auto name = component.name();
            auto screen = std::make_unique<Alpha::Engine::UI::LuaScreen>(runtime.ui());
            if (auto result = screen->setMaterial(component.surface()); !result)
                return result;
#if ALPHA_EDITOR
            auto path = std::filesystem::path(ALPHA_SCREEN_PATH).parent_path() / "ui" / (name + 3);
            auto source = Alpha::Engine::readDocumentFile(path);
            if (!source)
                return Alpha::Engine::fail(source.error());
            auto result = screen->open(source->data(), unsigned(source->size()));
#else
            const char* source = nullptr;
            for (const auto& item : Layout::screenSources)
                if (!std::strcmp(item.name, name))
                    source = item.source;
            if (!source)
                return Alpha::Engine::fail("Missing UI component");
            auto result = screen->open(source, unsigned(std::strlen(source)));
#endif
            if (!result)
                return result;
            screens.push_back({owner, std::move(screen)});
            return {};
        }
        Status updateScreens(Runtime& runtime, float dt) {
            for (auto it = screens.begin(); it != screens.end();) {
                if (!runtime.findObject(it->owner)) {
                    it = screens.erase(it);
                    continue;
                }
                if (auto status = it->script->update(dt); !status)
                    return status;
                ++it;
            }
            return {};
        }
#endif
        Status spawn(Runtime& runtime, const Layout::Placement& placement) {
            auto object = runtime.createObject(placement.name);
            if (!object)
                return Alpha::Engine::fail(object.error());
            const auto id = (*object)->id();
#if ALPHA_EDITOR
            ids.push_back(id);
            ++size;
#else
            ids[size++] = id;
#endif
            (*object)->transform() = placement.transform();
            if (placement.role == Layout::Role::Camera) {
                auto lens = (*object)->addComponent(
                    Alpha::Engine::Camera3D{.verticalFov = placement.rectangle.width});
                if (!lens)
                    return Alpha::Engine::fail(lens.error());
            } else if (placement.role == Layout::Role::Model) {
                if (!placement.model || !*placement.model) return Alpha::Engine::fail("Missing model path");
                Alpha::Engine::MeshRenderer renderer;
                renderer.model.path = placement.model;
                auto added = (*object)->addComponent(renderer);
                if (!added) return Alpha::Engine::fail(added.error());
            } else if (placement.role < Layout::Role::Camera) {
                auto shape = placement.rectangle;
#if ALPHA_EDITOR || ALPHA_SCENE_SPRITES
                if (placement.clip) {
                    sprites = true;
                    shape.a = 0;
                }
#endif
                auto rectangle = (*object)->addComponent(shape);
                if (!rectangle)
                    return Alpha::Engine::fail(rectangle.error());
            }
            if (placement.material && *placement.material) {
                Alpha::Engine::Material paint;
                paint.source = placement.material;
                auto added = (*object)->addComponent(paint);
                if (!added)
                    return Alpha::Engine::fail(added.error());
            }
            for (unsigned i = 0; i < placement.componentCount; ++i) {
                const auto& component = placement.components[i];
                if (auto status = Layout::configure(component, *object); !status)
                    return status;
#if ALPHA_SCENE_UI
                if (!std::strncmp(component.name(), "UI/", 3))
                    if (auto status = mount(runtime, id, component); !status)
                        return status;
#endif
            }
            return {};
        }

        Status clear(Runtime& runtime) {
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
    unsigned revision_{};
#if ALPHA_EDITOR
    static constexpr unsigned selectionCapacity = 0;
#else
    static constexpr unsigned selectionCapacity = Layout::capacity;
#endif
public:
    template<Alpha::Engine::ComponentMatch Match, class... Components>
    using Selection = Alpha::Engine::SceneSelection<selectionCapacity, Match, Components...>;

private:
    Selection<Alpha::Engine::ComponentMatch::Any, Components::Spin, Components::Velocity> motion_;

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

#if ALPHA_EDITOR
    const Layout::Level* levels_{};
    unsigned count_{}, first_{};
#else
    static constexpr auto levels_ = Layout::levels;
    static constexpr unsigned count_ = Layout::count, first_ = 0;
#endif

  public:
#if ALPHA_EDITOR
    void source(const Layout::Level* levels, unsigned count, unsigned first) {
        levels_ = levels;
        count_ = count;
        first_ = first;
    }
#endif
#if ALPHA_PS1
    using Storage = Alpha::Engine::Levels::SceneStorage<Layout::levels>;
#else
    using Storage = Alpha::Engine::Levels::SceneStorage;
#endif
    Layout::View view;
    const Layout::Level& currentLevel() const { return levels_[active_.index]; }
#if ALPHA_EDITOR || ALPHA_SCENE_SPRITES
    const Layout::SpriteClip* spriteClip(unsigned i) const {
        return i<active_.size ? levels_[index()].objects[i].clip : nullptr;
    }
#endif
#if ALPHA_PHYSICS_2D || ALPHA_PHYSICS_3D
    using ScenePhysics = Alpha::Engine::Physics::ScenePhysics;
    ScenePhysics physics;
    float pixelsPerUnit{16};
    void simulate(Runtime& runtime, float dt, auto&& before, float step = 1.f / 60) {
        physics.advance(dt, [&](unsigned i) { return object(runtime, i); }, before, step);
    }
#endif
    unsigned revision() const { return revision_; }
    unsigned objectCount() const { return active_.size; }
    template<class... Components, class F>
    Status each(Runtime& runtime, F&& visit) const {
        const auto revision = revision_;
        for (unsigned i = 0; i < active_.size; ++i) {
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
        return index < active_.size ? runtime.findObject(active_.ids[index]) : nullptr;
    }
    int parent(unsigned child) const { return child < active_.size ? active_.parents[child] : -1; }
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
        active_.parents[child] = parentIndex;
        return active_.sort();
    }
    void sync(Runtime& runtime) {
        if (!active_.linked)
            return;
        bool changed = false;
        for (unsigned i = 0; i < active_.branchCount; ++i) {
            auto index = active_.branches[i];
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
            auto* owner = object(runtime, p);
            if (!owner) {
                active_.parents[i] = -1;
                continue;
            }
            const auto& before = active_.previous[p];
            const auto& after = owner->transform();
            if (Layout::same(before, after))
                continue;
            if (auto* child = object(runtime, i))
                Layout::follow(child->transform(), before, after);
        }
        for (unsigned i = 0; i < active_.branchCount; ++i) {
            auto index = active_.branches[i];
            if (auto* item = object(runtime, index)) active_.previous[index] = item->transform();
        }
    }
    Status fitCanvas(Runtime& runtime) {
        if (!count_) return Alpha::Engine::fail("No scenes loaded");
        auto window = runtime.windows().main();
        if (!window) return {};
        auto width = window->width().value_or(0), height = window->height().value_or(0);
#if !ALPHA_PS1
        if (auto mouse = window->pointer(); mouse && mouse->drawableWidth > 0 && mouse->drawableHeight > 0) {
            width = mouse->drawableWidth;
            height = mouse->drawableHeight;
        }
#endif
        if (!width || !height) return {};
        view = {0, 0, width, height};
        const auto& level = levels_[index()];
        Alpha::Engine::Camera2D camera{};
        if (level.camera < 0) {
            const float scale = view.fit(level.canvasWidth, level.canvasHeight);
            camera = {-view.x / scale, -view.y / scale, scale};
#if ALPHA_PS1
            view = {0, 0, unsigned(level.canvasWidth), unsigned(level.canvasHeight)};
#endif
        }
        if (auto current = window->camera(); current && *current == camera) return {};
        return window->setCamera(camera.x, camera.y, camera.zoom);
    }
    int camera(Runtime& runtime) const {
        if (!active_.size) return -1;
        const auto& level = levels_[index()];
        if (level.camera < 0) return -1;
        Layout::CameraSelection selected;
        for (unsigned i = 0; i < active_.size; ++i) {
            if (level.objects[i].role != Layout::Role::Camera) continue;
            auto* candidate = object(runtime, i);
            if (!candidate || !candidate->active()) continue;
            if (auto* lens = candidate->getComponent<Alpha::Engine::Camera3D>())
                selected.consider(i, lens->priority);
        }
        return selected.index;
    }
    Status draw(Runtime& runtime) const {
        using namespace Alpha::Engine;
        const int selected = camera(runtime);
#if ALPHA_EDITOR || ALPHA_SCENE_SPRITES
        if (active_.sprites) {
            const auto& scene = levels_[index()];
            for (unsigned i = 0; i < scene.count; ++i) {
                const auto* clip = scene.objects[i].clip;
                if (!clip) continue;
                auto* item = object(runtime, i);
                if (!item || !item->active()) continue;
                auto* shape = item->getComponent<Rectangle>();
                if (!shape) continue;
                if (auto status = clip->paint(runtime, active_.seconds, item->transform(), *shape,
                                              view.x, view.y, float(view.width) / scene.canvasWidth); !status) return status;
            }
        }
#endif
        if (selected < 0) return {};
        const auto& level = levels_[index()];
        auto* eye = object(runtime, selected);
        Layout::Target target{runtime.draw(), view};
        return Layout::render(
            runtime, view, eye->transform(), *eye->getComponent<Camera3D>(), level.count,
            [&](unsigned i) -> Layout::Mesh {
                auto* item = object(runtime, i);
                if (!item || !item->active())
                    return {Layout::Role::Camera, {}, 0};
                const auto& p = level.objects[i];
                if (p.role == Layout::Role::Model) return {Layout::Role::Camera, {}, 0};
                const auto& r = p.rectangle;
                return {p.role, item->transform(), unsigned(r.r) << 16 | unsigned(r.g) << 8 | r.b,
                        item->getComponent<Material>()};
            },
            target);
    }
    Status start(Runtime& runtime) { return load(runtime, first_); }
    const char* name() const { return levels_[active_.index].name; }

    Status load(Runtime& runtime, unsigned index) {
        if (index >= count_)
            return Alpha::Engine::fail("Unknown level");
        Instance next{};
        next.index = index;
        const auto& level = levels_[index];
        for (unsigned i = 0; i < level.count; ++i) {
            if (auto result = next.spawn(runtime, level.objects[i]); !result) {
                (void)next.clear(runtime);
                return result;
            }
        }
        if (!next.connect(level)) {
            (void)next.clear(runtime);
            return Alpha::Engine::fail("Invalid scene hierarchy");
        }
        if (auto result = active_.clear(runtime); !result) {
            (void)next.clear(runtime);
            return result;
        }
        active_ = std::move(next);
        ++revision_;
#if ALPHA_PHYSICS_2D || ALPHA_PHYSICS_3D
        physics.reset();
#if ALPHA_PHYSICS_2D
        physics.pixelsPerUnit(pixelsPerUnit);
#endif
        for (unsigned i = 0; i < active_.size; ++i) {
            const auto& p = level.objects[i];
            if (p.role != Layout::Role::Camera &&
                !physics.add(i, *object(runtime, i), p.role > Layout::Role::Camera, p.rectangle.width, p.rectangle.height))
                return Alpha::Engine::fail("Physics body storage exhausted");
        }
#endif
        return {};
    }

    Status load(Runtime& runtime, const char* name) {
        if (name)
            for (unsigned i = 0; i < count_; ++i)
                if (!std::strcmp(name, levels_[i].name))
                    return load(runtime, i);
        return Alpha::Engine::fail("Unknown level");
    }

    template<class HandlesVelocity = std::nullptr_t>
    Status updateSystems(Runtime& runtime, float dt, HandlesVelocity handles = nullptr) {
        using namespace Alpha::Engine;
        if (!count_)
            return fail("No scenes loaded");
#if ALPHA_SCENE_UI
#if ALPHA_EDITOR
        if (!active_.screens.empty())
            runtime.ui().setViewport({view.x, view.y, int(view.width), int(view.height)});
#endif
        if (auto result = active_.updateScreens(runtime, dt); !result)
            return result;
#endif
#if ALPHA_EDITOR || ALPHA_SCENE_SPRITES
        if (active_.sprites && dt > 0) active_.seconds += dt;
#endif
        if (!runtime.mayHaveComponent<Components::Spin>() && !runtime.mayHaveComponent<Components::Velocity>())
            return {};
        auto advance = [dt](Vec3& v, const auto& speed) {
            v.x += speed.x * dt;
            v.y += speed.y * dt;
            v.z += speed.z * dt;
        };
        return motion_.each(*this, runtime, [&](unsigned, GameObject& obj) {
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

    Status update(Runtime& runtime, float dt) {
        using namespace Alpha::Engine;
        if (auto result = updateSystems(runtime, dt); !result)
            return result;
        return updateControls(runtime, dt);
    }
#if ALPHA_GAMEPAD && !ALPHA_PS1
    Alpha::Engine::GameInput samplePrimaryPad() {
        auto& pad = pads_[0];
        pad.sample(0);
        return pad.keys;
    }
#endif
    Status updateControls(Runtime& runtime, float dt) {
#if ALPHA_GAMEPAD && !ALPHA_PS1
        auto result = updateControls(runtime, dt, [&](unsigned port) {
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
        return updateControls(runtime, dt, [&](unsigned port) { return runtime.input(port); });
#endif
    }
    Status updateControls(Runtime& runtime, float dt, auto&& input) {
        using namespace Alpha::Engine;
        if (!count_) return fail("No scenes loaded");
        const auto next = (active_.index + 1) % count_;
        const auto& level = levels_[active_.index];
        auto destination = [&](GameInput keys) {
            if (keys.down(GameButton::Start)) return next;
            if (keys.down(GameButton::Select)) return (active_.index + count_ - 1) % count_;
            return count_;
        };
        const auto primary = input(0u);
        if (auto scene = destination(primary); scene != count_) return load(runtime, scene);
        bool controlled = false;
        for (unsigned i = 0; i < active_.size; ++i) {
            auto* player = object(runtime, i);
            if (!player || !player->active()) continue;
            const auto* binding = player->getComponent<Components::PlayerInput>();
            if (!binding || binding->player < 0) continue;
            controlled = true;
            const auto port = unsigned(binding->player);
            const auto keys = port ? input(port) : primary;
            if (auto scene = destination(keys); scene != count_) return load(runtime, scene);
            const int dx = keys.held(GameButton::Right) - keys.held(GameButton::Left);
            const int dy = keys.held(GameButton::Down) - keys.held(GameButton::Up);
#if ALPHA_PORTABLE_2D
            if (auto* rigid = player->getComponent<Components::RigidBody2D>()) {
                if (rigid->fixed) continue;
                const float speed = 100.f / (pixelsPerUnit > 0 ? pixelsPerUnit : 16.f);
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
#if ALPHA_PHYSICS_2D || ALPHA_PHYSICS_3D
        simulate(runtime, dt, [](float) {});
#endif
        sync(runtime);
        if (!controlled) return {};
        for (unsigned i = 0; i < active_.size; ++i) {
            auto* exit = object(runtime, i);
            if (!exit || !exit->active()) continue;
            const auto* trigger = exit->getComponent<Components::SceneExit>();
            if (!trigger || !trigger->enabled) continue;
            const auto* gate = exit->getComponent<Rectangle>();
            if (!gate) continue;
            const auto target = exit->transform().position;
            for (unsigned j = 0; j < active_.size; ++j) {
                if (i == j) continue;
                auto* player = object(runtime, j);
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
                    return load(runtime, next);
            }
        }
        return {};
    }
};

}
