#pragma once

#include "ColliderTool.hpp"
#include <Alpha/Engine/Authoring/DebugDraw.hpp>
#include <Alpha/Engine/Authoring/LevelFormat.hpp>
#include <Alpha/Engine/Authoring/MeshTarget.hpp>
#include <Alpha/Engine/CharacterMotor.hpp>
#include <Alpha/Engine/NpcComponents.hpp>
#include <Alpha/Engine/RigidBody.hpp>
#include <array>
#include <unordered_map>

namespace Editor {
class DebugGeometry {
    using Draw = Alpha::Engine::Authoring::DebugDraw;
    using Point = Draw::Point;
    using Vec3 = Alpha::Engine::Vec3;
    using Transform = Alpha::Engine::Transform;
    using Basis = Alpha::Engine::Levels::Basis;
    using Sprite = Alpha::Engine::Levels::SpriteClip;
    using Runtime = Alpha::Engine::Runtime;
    using Object = Alpha::Engine::GameObject;

    struct Canvas {
        Draw& draw;
        Point origin;
        float scale;

        void render(const Transform& pose, Point size, const Sprite* clip, bool bounds,
                    bool collider, bool circle, bool capsule, Vec3 colliderSize) const {
            const auto angle = pose.rotation.z * Basis::rad;
            const Point right{std::cos(angle), std::sin(angle)}, down{-right.y, right.x};
            const Point center = origin + Point{pose.position.x, pose.position.y} * scale;
            if (bounds && draw.enabled(Draw::Bounds)) {
                const Point extent{size.x * pose.scale.x * scale, size.y * pose.scale.y * scale};
                Point position = center;
                if (clip) {
                    position = position + right * ((.5f - clip->settings.pivotX * .001f) * extent.x) +
                               down * ((.5f - clip->settings.pivotY * .001f) * extent.y);
                }
                draw.box(position, extent, Draw::color(Draw::Bounds), angle);
            }
            if (!collider || !draw.enabled(Draw::Colliders)) return;
            size = Point{colliderSize.x, colliderSize.y} * scale;
            const auto color = Draw::color(Draw::Colliders);
            const auto radius = std::min(size.x, size.y) * .5f;
            if (circle) draw.circle(center, radius, color);
            else if (!capsule) draw.box(center, size, color, angle);
            else if (!angle) draw.capsule(center, size, color);
            else {
                const auto axis = size.x > size.y ? right : down;
                const Point normal{-axis.y, axis.x};
                const auto offset = axis * (.5f * std::max(size.x, size.y) - radius);
                auto last = normal * -radius;
                for (int i = 1; i <= 16; ++i) {
                    const float a = (i * 11.25f - 90.f) * Basis::rad;
                    const auto next = axis * (radius * std::cos(a)) + normal * (radius * std::sin(a));
                    draw.line(center + offset + last, center + offset + next, color);
                    draw.line(center - offset - last, center - offset - next, color);
                    last = next;
                }
                draw.line(center - offset + last, center + offset + last, color);
                draw.line(center - offset - last, center + offset - last, color);
            }
        }
    };
    struct Camera {
        Draw& draw;
        Vec3 eye;
        Basis basis;
        Point center;
        float focal;
        Camera(Draw& target, const Transform& pose, float fov)
            : draw(target), eye(pose.position), basis(pose.rotation),
              center{draw.x() + draw.width() * .5f, draw.y() + draw.height() * .5f},
              focal(draw.height() * .5f / std::tan(fov * .5f * Basis::rad)) {}
        Vec3 local(Vec3 v) const {
            return basis.local({v.x - eye.x, v.y - eye.y, v.z - eye.z});
        }
        Point project(Vec3 p) const { return center + Point{p.x, -p.y} * (-focal / p.z); }
        void line(Vec3 a, Vec3 b, unsigned color) const {
            auto clip = [](Vec3& p, Vec3 q, float z) {
                const auto t = (z - p.z) / (q.z - p.z);
                p = {p.x + t * (q.x - p.x), p.y + t * (q.y - p.y), z};
            };
            if ((a.z > -.1f && b.z > -.1f) || (a.z < -4096 && b.z < -4096)) return;
            if (a.z > -.1f) clip(a, b, -.1f);
            if (b.z > -.1f) clip(b, a, -.1f);
            if (a.z < -4096) clip(a, b, -4096);
            if (b.z < -4096) clip(b, a, -4096);
            draw.line(project(a), project(b), color);
        }
        void box(const Transform& pose, Draw::Layer layer) const {
            const Basis axes(pose.rotation);
            std::array<Vec3, 8> points;
            for (int i = 0; i < 8; ++i) {
                points[i] = local(axes.shift(pose.position, (i & 1 ? .5f : -.5f) * pose.scale.x,
                                             (i & 2 ? .5f : -.5f) * pose.scale.y,
                                             (i & 4 ? .5f : -.5f) * pose.scale.z));
                for (int bit : {1, 2, 4})
                    if (i & bit) line(points[i ^ bit], points[i], Draw::color(layer));
            }
        }
        void collider(Transform pose, Vec3 size, bool sphere, bool capsule) const {
            pose.scale = size;
            ColliderTool::outline(pose, true, sphere, capsule, [&](Vec3 a, Vec3 b) {
                line(local(a), local(b), Draw::color(Draw::Colliders));
            });
        }
        void model(Runtime& runtime, const Transform& pose, const auto& path) const {
            auto mesh = runtime.resources().load<Alpha::Engine::Model>(path);
            if (mesh && !(**mesh).vertices.empty())
                box(Alpha::Engine::Authoring::meshBounds((**mesh).vertices, pose, Basis(pose.rotation)), Draw::Bounds);
        }
    };
    static bool done(const Draw& draw) {
        return draw.size() >= Draw::capacity || (!draw.enabled(Draw::Bounds) && !draw.enabled(Draw::Colliders));
    }

  public:
    static void scene(Draw& draw, Runtime& runtime, auto& viewport, const auto& scene, auto spriteFor) {
        if (done(draw)) return;
        const auto& area = viewport.area;
        const auto& view = viewport.canvasView.canvas;
        const float scale = viewport.scale * view.zoom;
        const Canvas canvas{draw, {std::round(area.x + area.w * .5f - view.x * scale),
                                   std::round(area.y + area.h * .5f - view.y * scale)}, scale};
        const int index = scene.camera();
        const auto* lens = index < 0 ? nullptr : &scene.objects[index];
        const unsigned mask = lens ? lens->cameraMask() : ~0u;
        const Camera camera(draw, lens ? viewport.world.camera().eye(*lens) : Transform{}, lens ? lens->cameraFov() : 60.f);
        for (const auto& item : scene.objects) {
            if (done(draw)) break;
            if (!draw.accepts(item.id)) continue;
            const auto p = item.placement();
            const auto pose = p.transform();
            const bool bounds = draw.enabled(Draw::Bounds) && item.renderable() && (mask & item.renderMask());
            auto body = [&](std::string_view type) {
                return draw.enabled(Draw::Colliders) &&
                       std::ranges::any_of(item.components, [&](const auto& part) { return part.type == type; });
            };
            if (!item.spatial()) {
                canvas.render(pose, {p.rectangle.width, p.rectangle.height}, bounds ? spriteFor(item) : nullptr, bounds,
                              body("RigidBody2D"), item.bits("RigidBody2D", "circle", 0), item.bits("RigidBody2D", "capsule", 0),
                              body("RigidBody2D") ? ColliderTool::size(item) : Vec3{});
            } else if (lens) {
                if (bounds) {
                    if (p.model) camera.model(runtime, pose, p.model);
                    else camera.box(pose, Draw::Bounds);
                    if (p.secondary) camera.box(p.primitiveTransform(), Draw::Bounds);
                }
                if (body("CharacterController3D") || body("CharacterMotor")) {
                    auto upright = pose;
                    upright.rotation = {};
                    Alpha::Engine::Physics::CharacterController3D shape;
                    if (auto* npc = ColliderTool::component(item, "Npc")) {
                        shape.radius = ColliderTool::get(*npc, "radius", Alpha::Engine::AI::Npc{}.radius);
                        shape.height = ColliderTool::get(*npc, "height", Alpha::Engine::AI::Npc{}.height);
                    }
                    auto size = body("CharacterController3D") ? ColliderTool::size(item)
                        : Vec3{2 * shape.radius, shape.height, 2 * shape.radius};
                    if (body("CharacterMotor") || body("Npc")) upright.position.y += .5f * size.y;
                    camera.collider(upright, size, false, true);
                } else if (body("RigidBody3D")) {
                    camera.collider(pose, ColliderTool::size(item), item.bits("RigidBody3D", "sphere", 0),
                                    item.bits("RigidBody3D", "capsule", 0));
                }
            }
        }
    }
    static void playing(Draw& draw, Runtime& runtime, auto& play, const auto& scene) {
        using namespace Alpha::Engine;
        if (done(draw) && !draw.enabled(Draw::Paths)) return;
        const auto scale = std::min(float(draw.width()) / scene.canvasWidth, float(draw.height()) / scene.canvasHeight);
        const Canvas canvas{draw, {float(draw.x()), float(draw.y())}, scale};
        std::unordered_map<std::uint64_t, const Sprite*> clips;
        if constexpr (requires { play.spriteClip(0); }) {
            if (draw.enabled(Draw::Bounds))
                for (unsigned i = 0; i < scene.objects.size(); ++i)
                    if (auto* clip = play.spriteClip(i))
                        if (auto* item = play.object(runtime, i)) clips.emplace(item->id(), clip);
        }
        const Object* lens{};
        int priority{};
        bool primary{};
        unsigned mask = ~0u;
        runtime.each<GameObject>([&](const Object& item) {
            auto* camera = item.getComponent<Camera3D>();
            if (!item.active() || !camera) return;
            const auto* channel = item.getComponent<CameraView>();
            const bool main = !channel || !channel->channel;
            if (lens && (main < primary || (main == primary && camera->priority <= priority))) return;
            lens = &item;
            priority = camera->priority;
            primary = main;
            mask = channel ? channel->mask : ~0u;
        });
        const Camera camera(draw, lens ? lens->transform() : Transform{},
                            lens ? lens->getComponent<Camera3D>()->verticalFov : 60.f);
        if constexpr (requires { play.npcRoutes([](auto, auto) {}); }) {
            if (lens && draw.enabled(Draw::Paths)) play.npcRoutes([&](std::uint64_t id, std::span<const Vec3> path) {
                if (!draw.accepts(id) || draw.size() >= Draw::capacity) return;
                const auto* actor = runtime.findObject(id);
                if (!actor || !actor->active()) return;
                auto from = camera.local(actor->transform().position);
                for (auto point : path) {
                    const auto to = camera.local(point);
                    camera.line(from, to, Draw::color(Draw::Paths));
                    from = to;
                }
            });
        }
        if (done(draw)) return;
        runtime.each<GameObject>([&](const Object& item) {
            if (done(draw) || !item.active() || !draw.accepts(item.id())) return;
            const auto& pose = item.transform();
            const auto* bits = item.getComponent<RenderMask>();
            const auto* layer = item.getComponent<RenderLayer>();
            const bool visible = draw.enabled(Draw::Bounds) && (mask & (bits ? bits->bits : 1u)) && (!layer || layer->visible);
            auto* rect = item.getComponent<Alpha::Engine::Rectangle>();
            auto* flat = item.getComponent<Physics::RigidBody2D>();
            if (rect || flat) {
                const auto it = clips.find(item.id());
                canvas.render(pose, rect ? Point{rect->width, rect->height} : Point{1, 1},
                              it == clips.end() ? nullptr : it->second, rect && visible,
                              flat, flat && flat->circle, flat && flat->capsule,
                              flat ? Physics::ColliderSize::forObject(item, {rect ? rect->width : 1.f,
                                                                           rect ? rect->height : 1.f, 1.f}) : Vec3{});
            }
            if (!lens) return;
            if (visible) {
                if (auto* mesh = item.getComponent<MeshRenderer>()) camera.model(runtime, pose, mesh->model.path);
                if (item.getComponent<Levels::Primitive3D>()) {
                    auto primitive = pose;
                    if (auto* extra = item.getComponent<Levels::PrimitiveMaterial>()) {
                        primitive.scale.x *= extra->scale.x;
                        primitive.scale.y *= extra->scale.y;
                        primitive.scale.z *= extra->scale.z;
                    }
                    camera.box(primitive, Draw::Bounds);
                }
            }
            if (draw.enabled(Draw::Colliders)) {
                const auto* controller = item.getComponent<Physics::CharacterController3D>();
                const auto* motor = item.getComponent<Physics::CharacterMotor>();
                if (controller || motor) {
                    auto upright = pose;
                    upright.rotation = {};
                    const auto* npc = item.getComponent<AI::Npc>();
                    const auto shape = npc ? npc->capsule(item) : controller ? *controller : Physics::CharacterController3D{};
                    if (motor || npc) upright.position.y += shape.height * .5f;
                    const float diameter = 2.f * shape.radius;
                    camera.collider(upright, {diameter, shape.height, diameter}, false, true);
                } else if (auto* body = item.getComponent<Physics::RigidBody3D>()) {
                    camera.collider(pose, Physics::ColliderSize::forObject(item, pose.scale), body->sphere, body->capsule);
                }
            }
        });
    }
};
}
