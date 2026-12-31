#pragma once

#include "SceneController.hpp"

namespace Editor {

// A transient view of authored objects. The game keeps world-space transforms,
// including parent motion. Reapplying the hierarchy here would move children twice.
class LiveScene {
    struct Gesture {
        unsigned source{};
        std::uint64_t id{};
        Transform start{};
        Object::Pose pose{};
    };
    struct State {
        Document projected{{}, true};
        std::uint64_t revision{};
        int page{-1};
        Links links;
        std::vector<int> source, visible;
        std::optional<Gesture> drag;
        GameMeshRenderer picking;
    };
    std::unique_ptr<State> state_;

    static void color(Object& o, unsigned rgb) {
        constexpr char hex[] = "0123456789abcdef";
        o.color.resize(7);
        o.color[0] = '#';
        for (int i = 6; i; --i, rgb >>= 4) o.color[i] = hex[rgb & 15];
    }
    static int units(float value) {
        return std::isfinite(value) ? int(std::lround(std::clamp(value, -1000000.f, 1000000.f))) : 0;
    }
    static void field(Object& o, std::string_view type, std::string_view key, double value, double fallback) {
        for (auto& entry : o.components) {
            if (entry.type != type) continue;
            for (auto& field : entry.fields)
                if (field.name == key) {
                    field.value = value;
                    return;
                }
            if (value != fallback) entry.fields.push_back({std::string(key), value});
            return;
        }
        if (value != fallback) o.components.push_back({std::string(type), {{std::string(key), value}}});
    }
    static void project(Object& o, const Object& source, GameObject& instance) {
        const auto& t = instance.transform();
        const float unit = o.spatial() ? 100.f : 1.f;
        o.x = units(t.position.x * unit);
        o.y = units(t.position.y * unit);
        o.z = units(t.position.z * unit);
        o.rx = units(std::remainder(t.rotation.x, 360.f));
        o.ry = units(std::remainder(t.rotation.y, 360.f));
        o.rz = units(std::remainder(t.rotation.z, 360.f));
        if (o.spatial() && !o.parts.legacyCamera) {
            o.scaleX = t.scale.x / (std::max(1, source.width) * .01f);
            o.scaleY = t.scale.y / (std::max(1, source.height) * .01f);
            o.scaleZ = t.scale.z / (std::max(1, source.depth) * .01f);
        }
        if (o.parts.renderer == Object::Renderer::Rectangle) {
            if (auto* rect = instance.getComponent<Rectangle>()) {
                o.width = std::max(1, units(rect->width * std::abs(t.scale.x)));
                o.height = std::max(1, units(rect->height * std::abs(t.scale.y)));
                color(o, (unsigned(rect->r) << 16) | (unsigned(rect->g) << 8) | rect->b);
            }
        } else if (o.parts.renderer == Object::Renderer::Primitive) {
            if (auto* primitive = instance.getComponent<Levels::Primitive3D>()) {
                o.parts.shape = primitive->role() == Levels::Role::Pyramid ? "Pyramid" : "Cube";
                color(o, primitive->color);
            }
        } else if (o.parts.renderer == Object::Renderer::Mesh) {
            if (auto* mesh = instance.getComponent<MeshRenderer>()) o.model = mesh->model.path;
        }
        if (o.renderable()) {
            const auto* material = instance.getComponent<Material>();
            o.material = material && !material->source.empty() ? material->source : source.material;
            const auto* mask = instance.getComponent<RenderMask>();
            field(o, "RenderMask", "bits", mask ? mask->bits : 1, 1);
            field(o, "RenderLayer", "visible", 1, 1);
        }
        if (o.hasCamera()) {
            if (const auto* camera = instance.getComponent<Camera3D>()) {
                if (o.parts.legacyCamera) o.width = units(camera->verticalFov);
                field(o, "Camera3D", "verticalFov", camera->verticalFov, o.parts.legacyCamera ? o.width : 60);
                field(o, "Camera3D", "priority", camera->priority, 0);
            }
            const auto* view = instance.getComponent<CameraView>();
            field(o, "CameraView", "mask", view ? view->mask : ~0u, ~0u);
            field(o, "CameraView", "channel", view ? view->channel : 0, 0);
        }
    }
    static bool editable(PlaySession& play, const Selection& selection) {
        const auto sim = play.simulation();
        return !sim.replaying && !sim.recording && !sim.seeking && selection.selectedIds.size() <= 1;
    }
public:
    void clear() { state_.reset(); }
    bool dragging() const { return state_ && state_->drag.has_value(); }
    void cancel(SceneController& view) {
        if (!dragging()) return;
        view.transform.cancel();
        view.canvasView.cancel();
        state_->drag.reset();
    }
    int source(int index) const {
        return state_ && unsigned(index) < state_->source.size() ? state_->source[index] : -1;
    }
    void selection(const Selection& from) {
        auto& projected = state_->projected.edit;
        projected.index = unsigned(from.index) < state_->visible.size() ? state_->visible[from.index] : -1;
        projected.selectedIds = from.selectedIds;
        projected.anchorId = from.anchorId;
    }
    SceneController::Projection sync(Document& doc, Runtime& runtime, PlaySession& play, SceneController& view) {
        if (!state_) state_ = std::make_unique<State>();
        auto& s = *state_;
        auto& edit = s.projected.edit;
        auto& scene = edit.scene();
        const auto& input = doc.edit.scene();
        if (s.page != doc.edit.page || s.revision != doc.revision() || s.visible.size() != input.objects.size()) {
            cancel(view);
            s.page = doc.edit.page;
            s.revision = doc.revision();
            s.visible.resize(input.objects.size());
            s.source.clear();
            scene.objects.clear();
            scene.canvasWidth = input.canvasWidth;
            scene.canvasHeight = input.canvasHeight;
            scene.name = input.name;
            scene.unitScale = input.unitScale;
            scene.unitAlias = input.unitAlias;
            if (!s.links.resolve(input.objects)) s.links.parents.assign(input.objects.size(), -1);
        }
        if (s.drag) {
            const auto* obj = play.object(runtime, s.drag->source);
            if (obj && obj->id() == s.drag->id && obj->active() && play.paused && !play.step &&
                doc.edit.index == int(s.drag->source) && editable(play, doc.edit)) return {&s.projected, true};
            cancel(view);
        }
        const int camera = input.camera();
        int count{};
        for (int i = 0; i < int(input.objects.size()); ++i) {
            auto* instance = play.object(runtime, i);
            const auto& original = input.objects[i];
            bool visible = instance && instance->active();
            if (visible && original.renderable()) {
                if (auto* layer = instance->getComponent<RenderLayer>()) visible = layer->visible;
            }
            s.visible[i] = -1;
            if (!visible) continue;
            if (count == int(s.source.size())) {
                s.source.push_back(i);
                scene.objects.push_back(original);
            } else if (s.source[count] != i) {
                s.source[count] = i;
                scene.objects[count] = original;
            }
            s.visible[i] = count;
            project(scene.objects[count], original, *instance);
            ++count;
        }
        scene.objects.resize(count);
        s.source.resize(count);
        // A live object can outlast its parent. Keep its current world position.
        for (int i = 0; i < count; ++i) {
            int parent = s.links.parents[s.source[i]];
            scene.objects[i].parent = parent >= 0 && s.visible[parent] >= 0 ? input.objects[parent].id : 0;
        }
        // The authoring camera remains usable even if the game deactivated
        // every lens. Never draw or pick that fallback as a live object.
        if (camera >= 0 && scene.camera() < 0) {
            const auto& lens = input.objects[camera];
            Object fallback{"", "Camera", lens.x, lens.y, units(lens.cameraFov()), 100, "#ffffff",
                            lens.z, 100, lens.rx, lens.ry, lens.rz};
            fallback.id = lens.id;
            scene.objects.push_back(std::move(fallback));
            s.source.push_back(-1);
        }
        selection(doc.edit);
        const auto* item = edit.object();
        const bool allowed = item && !item->parts.legacyCamera && editable(play, doc.edit) &&
            view.transform.mode() != TransformTool::Mode::Collider &&
            (item->spatial() || view.transform.mode() != TransformTool::Mode::Scale);
        return {&s.projected, allowed};
    }

    // Apply only changed axes, keeping subpixel positions and unedited rotations.
    // The game sees the finished gesture once, never an intermediate drag.
    Status finish(Document& doc, Runtime& runtime, PlaySession& play, SceneController& view,
                  const PointerState& mouse, auto capture) {
        auto& s = *state_;
        auto* item = s.projected.edit.object();
        if (!item || doc.edit.index < 0 || source(s.projected.edit.index) != doc.edit.index) {
            cancel(view);
            return {};
        }
        if (view.transform.dragging() || view.canvasView.dragging()) {
            if (!s.drag) {
                const auto i = unsigned(doc.edit.index);
                if (auto* live = play.object(runtime, i); live && live->active()) {
                    s.drag.emplace(i, live->id(), live->transform(), item->pose());
                    play.paused = true;
                    play.step = false;
                }
            }
            return {};
        }
        if (!s.drag) return {};
        const auto gesture = *s.drag;
        s.drag.reset();
        if (!mouse.released) return {};
        auto* live = play.object(runtime, gesture.source);
        if (!live || live->id() != gesture.id || !live->active() || !Levels::same(gesture.start, live->transform()))
            return fail("Live object changed during drag");
        auto next = item->placement().transform();
        const auto& p = gesture.pose;
        auto& t = live->transform();
        if (item->x != p.x) t.position.x = next.position.x;
        if (item->y != p.y) t.position.y = next.position.y;
        if (item->rz != p.rz) t.rotation.z = next.rotation.z;
        if (item->spatial()) {
            if (item->z != p.z) t.position.z = next.position.z;
            if (item->rx != p.rx) t.rotation.x = next.rotation.x;
            if (item->ry != p.ry) t.rotation.y = next.rotation.y;
            if (item->scaleX != p.scaleX) t.scale.x = next.scale.x;
            if (item->scaleY != p.scaleY) t.scale.y = next.scale.y;
            if (item->scaleZ != p.scaleZ) t.scale.z = next.scale.z;
        }
        if (Levels::same(gesture.start, t)) return {};
        auto result = capture(live, &gesture.start);
        if (!result) t = gesture.start;
        return result;
    }

    Result<int> pick(Runtime& runtime, Levels::View view, float scale, float x, float y, auto sprite) {
        auto& scene = state_->projected.edit.scene();
        const int camera = scene.camera();
        const unsigned mask = camera < 0 ? ~0u : scene.objects[camera].cameraMask();
        for (int i = int(scene.objects.size()) - 1; i >= 0; --i) {
            const auto& o = scene.objects[i];
            if (!o.spatial() && o.renderable() && (o.renderMask() & mask) &&
                TransformTool::hit(o, (x - view.x) / scale, (y - view.y) / scale, sprite(o))) return source(i);
        }
        if (camera < 0 || source(camera) < 0) return -1;
        const auto& lens = scene.objects[camera];
        const auto eye = lens.placement().transform();
        Authoring::TrianglePicker hit{int(x - view.x), int(y - view.y)};
        auto& renderer = state_->picking;
        auto status = Levels::render(runtime, view, eye, Camera3D{lens.cameraFov()}, unsigned(scene.objects.size()),
            [&](unsigned i, bool secondary) -> Levels::Mesh {
                const auto& o = scene.objects[i];
                if (!o.spatial() || !o.renderable() || !(o.renderMask() & mask) || (secondary && !o.extraPrimitive()))
                    return {Levels::Role::Camera, {}, 0};
                auto p = o.placement();
                if (secondary) return {p.secondary.shape, p.primitiveTransform(), 0};
                auto pose = p.transform();
                auto* model = p.model ? renderer.lodModel(o.meshLevels(), o.model, pose) : nullptr;
                if (p.model && !model) return {Levels::Role::Camera, {}, 0};
                return {p.role, pose, 0, nullptr, model ? model->c_str() : nullptr};
            }, hit, -1, true, &renderer);
        if (!status) return fail(status.error());
        return source(hit.hit);
    }
};
}
