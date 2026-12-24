#pragma once

#include "SceneNavigation.hpp"

namespace Editor {
class TransformTool {
    static constexpr float rad = .01745329252f;
    bool rotate_{}, dragging_{}, moved_{};
    int axis_{}, page_{}, index_{};
    unsigned revision_{};
    float x_{}, y_{}, cx_{}, cy_{};
    struct Member {
        int index, root;
        Transform original, changed;
    };
    Transform original_;
    std::vector<Member> roots_, branch_;
    bool captured_{};

    static int angle(float delta, int start, bool snap) {
        int step = snap ? 15 : 1;
        return int(std::remainder(start + std::round(delta / step) * step, 360.f));
    }

  public:
    bool rotating() const { return rotate_; }
    bool dragging() const { return dragging_; }
    void cancel() { dragging_ = moved_ = false; }
    void rotate(bool enabled) {
        cancel();
        rotate_ = enabled;
        axis_ = 0;
    }
    void axis(int value) {
        if (!dragging_) axis_ = axis_ == value ? 0 : value;
    }
    void controls(Surface& ui, int x, int y, bool spatial) {
        if (ui.button({x, y, 50, 22}, "Move", !rotate_)) rotate(false);
        if (ui.button({x + 52, y, 54, 22}, "Rotate", rotate_)) rotate(true);
        if (spatial && rotate_) {
            for (int i = 1; i <= 3; ++i)
                if (ui.button({x + 108 + (i - 1) * 22, y, 21, 22},
                              i == 1   ? "X"
                              : i == 2 ? "Y"
                                       : "Z",
                              axis_ == i))
                    axis(i);
        }
    }
    void begin(Document& doc, float x, float y, float cx = 0, float cy = 0) {
        auto& e = doc.edit;
        if (!e.object() || e.object()->role == "Camera") return;
        page_ = e.page;
        index_ = e.index;
        revision_ = doc.history().head();
        x_ = x;
        y_ = y;
        cx_ = cx;
        cy_ = cy;
        captured_ = false;
        dragging_ = true;
        moved_ = false;
    }
    static Vec3 point(const Transform& eye, const Object& camera, Box view, float x, float y,
                      Vec3 pivot = {}) {
        Alpha::Engine::Levels::Basis basis(eye.rotation);
        const auto& p = eye.position;
        float d = std::max(.1f, basis.local({p.x - pivot.x, p.y - pivot.y, p.z - pivot.z}).z);
        float scale = 2 * d * std::tan(camera.width * rad * .5f) / std::max(1, view.h);
        return basis.shift(p, (x - view.x - view.w * .5f) * scale, (view.y + view.h * .5f - y) * scale, -d);
    }
    void update(Document& doc, const PointerState& mouse, bool snap, Box view, Transform eye = {}) {
        auto& edit = doc.edit;
        if (!dragging_) return;
        if ((!mouse.down && !mouse.released) || edit.page != page_ || edit.index != index_ ||
            revision_ != doc.history().head() || !edit.object()) {
            cancel();
            return;
        }
        if (mouse.released) dragging_ = false;
        const float dx = mouse.x - x_, dy = mouse.y - y_;
        if (!moved_ && std::abs(dx) + std::abs(dy) < 3) return;
        auto& scene = edit.scene();
        const bool spatial = edit.object()->spatial();
        if (!captured_) {
            original_ = edit.object()->placement().transform();
            roots_.clear();
            branch_.clear();
            auto selected = edit.selection();
            Links links;
            if (!links.resolve(scene.objects)) {
                cancel();
                return;
            }
            if (std::ranges::find(selected, index_) == selected.end())
                selected.push_back(index_);
            std::vector<int> selectedRoots;
            for (int root : selected) {
                bool nested = false;
                for (int parent = links.parents[root]; parent >= 0; parent = links.parents[parent])
                    nested |= std::ranges::find(selected, parent) != selected.end();
                if (!nested)
                    selectedRoots.push_back(root);
            }
            for (int root : selectedRoots) {
                roots_.push_back({root, root, scene.objects[root].placement().transform(), {}});
                for (int index : scene.branch(root))
                    if (index != root)
                        branch_.push_back({index, root, scene.objects[index].placement().transform(), {}});
            }
            captured_ = true;
        }
        auto next = original_;
        auto& r = next.rotation;
        if (rotate_) {
            if (!spatial) {
                auto delta = std::atan2(mouse.y - cy_, mouse.x - cx_) - std::atan2(y_ - cy_, x_ - cx_);
                if (std::hypot(x_ - cx_, y_ - cy_) < 5) delta = dx * rad;
                r.z = angle(delta / rad, int(r.z), snap);
            } else {
                if (axis_ == 0 || axis_ == 1) r.x = angle((axis_ ? dx - dy : -dy) * .5f, int(r.x), snap);
                if (axis_ == 0 || axis_ == 2) r.y = angle((axis_ ? dx - dy : dx) * .5f, int(r.y), snap);
                if (axis_ == 3) r.z = angle((dx - dy) * .5f, int(r.z), snap);
            }
        } else {
            const auto& camera = scene.objects[scene.camera()];
            auto a = point(eye, camera, view, x_, y_, original_.position);
            auto b = point(eye, camera, view, mouse.x, mouse.y, original_.position);
            float step = snap ? .25f : .01f;
            auto move = [&](float delta) { return std::round(delta / step) * step; };
            if (std::abs(dx) + std::abs(dy) < 3) b = a;
            next.position.x += move(b.x - a.x);
            next.position.y += move(b.y - a.y);
            next.position.z += move(b.z - a.z);
        }
        if (Alpha::Engine::Levels::same(next, edit.object()->placement().transform())) return;
        auto allowed = [spatial, &scene](Vec3 p) {
            if (spatial) return std::abs(p.x) <= 1000 && std::abs(p.y) <= 1000 && std::abs(p.z) <= 1000;
            return p.x >= -.49f && p.x <= scene.canvasWidth + .49f && p.y >= -.49f && p.y <= scene.canvasHeight + .49f;
        };
        if (!allowed(next.position)) return;
        auto rotationDelta = [&](float original, float changed) {
            return std::remainder(changed - original, 360.f);
        };
        for (auto& root : roots_) {
            root.changed = root.original;
            if (root.index == index_) {
                root.changed = next;
                continue;
            }
            Alpha::Engine::Levels::follow(root.changed, original_, next);
            root.changed.rotation.x += rotationDelta(original_.rotation.x, next.rotation.x);
            root.changed.rotation.y += rotationDelta(original_.rotation.y, next.rotation.y);
            root.changed.rotation.z += rotationDelta(original_.rotation.z, next.rotation.z);
            if (!allowed(root.changed.position)) return;
        }
        for (auto& child : branch_) {
            auto root = std::ranges::find(roots_, child.root, &Member::index);
            if (root == roots_.end())
                continue;
            child.changed = child.original;
            Alpha::Engine::Levels::follow(child.changed, root->original, root->changed);
            if (!allowed(child.changed.position)) return;
        }
        if (!moved_) {
            doc.store((rotate_ ? "Rotate " : "Move ") + edit.object()->name);
            revision_ = doc.history().head();
            moved_ = true;
        }
        auto pose = [spatial](Object& obj, const Transform& t) {
            float scale = spatial ? 100.f : 1.f;
            obj.x = std::lround(t.position.x * scale);
            obj.y = std::lround(t.position.y * scale);
            obj.z = std::lround(t.position.z * scale);
            obj.rx = std::lround(t.rotation.x);
            obj.ry = std::lround(t.rotation.y);
            obj.rz = std::lround(t.rotation.z);
        };
        for (const auto& root : roots_)
            pose(scene.objects[root.index], root.changed);
        for (const auto& child : branch_)
            pose(scene.objects[child.index], child.changed);
    }
    static Status check(const std::filesystem::path& file) {
        Document doc(file);
        auto& scene = doc.edit.scene();
        scene.append({"Root", "Rectangle", 160, 120, 56, 18, "#ffffff"});
        scene.append({"Child", "Rectangle", 200, 120, 10, 10, "#ffffff"}, 0);
        doc.edit.index = 0;
        TransformTool tool;
        tool.rotate(true);
        tool.begin(doc, 180, 120, 160, 120);
        tool.update(doc, {.x = 170, .y = 130, .down = true}, false, {});
        tool.update(doc, {.x = 160, .y = 140, .released = true}, false, {});
        if (scene.objects[0].rz != 90 || scene.objects[1].x != 160 || scene.objects[1].y != 160 ||
            scene.objects[1].rz != 90 || !hit(scene.objects[0], 160, 140) || hit(scene.objects[0], 180, 120))
            return fail("2D rotation failed");
        doc.undo();
        if (doc.edit.object()->rz != 0 || doc.edit.scene().objects[1].x != 200)
            return fail("Rotation undo failed");
        doc.undo(true);
        doc.edit.data.scenes.push_back({"Spatial", {}});
        doc.edit.page = 1;
        doc.edit.scene().append({"Eye", "Camera", 0, 0, 60, 100, "#ffffff", 500});
        doc.edit.index = doc.edit.scene().append({"Imported", "Model", 0, 0, 100, 100, "#ffffff"});
        doc.edit.object()->model = "models/mesh.obj";
        tool.axis(2);
        tool.begin(doc, 10, 10);
        tool.update(doc, {.x = 130, .y = 10, .released = true}, false, {});
        if (doc.edit.object()->ry != 60 || doc.edit.object()->rx != 0) return fail("3D rotation failed");
        if (auto result = doc.save(); !result) return result;
        if (auto result = doc.load(); !result) return result;
        const auto& loaded = doc.edit.data.scenes;
        if (loaded[0].objects[0].rz != 90 || loaded[1].objects[1].ry != 60 ||
            loaded[1].objects[1].model != "models/mesh.obj")
            return fail("Scene transform or model not restored");
        Document grouped(file);
        auto& groupScene = grouped.edit.scene();
        groupScene.append({"Eye", "Camera", 0, 0, 60, 100, "#ffffff", 500});
        const int first = groupScene.append({"First", "Cube", 0, 0, 100, 100, "#ffffff"});
        const int second = groupScene.append({"Second", "Cube", 200, 0, 100, 100, "#ffffff"});
        grouped.edit.select({first, second}, first);
        TransformTool groupTool;
        groupTool.rotate(true);
        groupTool.axis(1);
        groupTool.begin(grouped, 10, 10);
        groupTool.update(grouped, {.x = 20, .y = 10, .released = true}, false, {});
        if (groupScene.objects[first].rx != 5 || groupScene.objects[second].rx != 5)
            return fail("Group rotation did not update every selected object");
        return {};
    }
    static bool hit(const Object& o, float x, float y, const SpriteClip* sprite=nullptr) {
        const float c = std::cos(o.rz * rad), s = std::sin(o.rz * rad);
        if (sprite) {
            x += (sprite->settings.pivotX*.001f-.5f)*o.width*c - (sprite->settings.pivotY*.001f-.5f)*o.height*s;
            y += (sprite->settings.pivotX*.001f-.5f)*o.width*s + (sprite->settings.pivotY*.001f-.5f)*o.height*c;
        }
        return std::abs(c * (x - o.x) + s * (y - o.y)) <= o.width * .5f &&
               std::abs(c * (y - o.y) - s * (x - o.x)) <= o.height * .5f;
    }
    static bool sprite(GameFrame& frame, const Object& o, float x, float y, float scale,
                       const SpriteClip& clip, bool selected, Box visible) {
        if (!clip.draw(frame,0,x,y,o.width,o.height,scale,o.rz,o.rgb(),0,
                       {visible.x,visible.y,visible.w,visible.h})) return false;
        if (!selected) return true;
        const auto c = std::cos(o.rz*rad), s = std::sin(o.rz*rad);
        for (int i : {0,1})
            for (int j : {0,1}) {
                float u = (i-clip.settings.pivotX*.001f)*o.width*scale;
                float v = (j-clip.settings.pivotY*.001f)*o.height*scale;
                if (!frame.fill(int(x+c*u-s*v)-3,int(y+s*u+c*v)-3,6,6,0xffa547)) return false;
            }
        return frame.fill(int(x)-3,int(y)-3,6,6,0x56ddff);
    }
    static bool draw(GameFrame& frame, const Object& o, float x, float y, float scale,
                     const Material* material, bool selected) {
        const auto c = std::cos(o.rz * rad), s = std::sin(o.rz * rad);
        auto p = [&](float u, float v) {
            return DrawCommand::Point{short(std::round(x + (c * u - s * v) * scale)),
                                      short(std::round(y + (s * u + c * v) * scale))};
        };
        float w = o.width * .5f, h = o.height * .5f;
        DrawCommand q{{p(-w, -h), p(w, -h), p(w, h), p(-w, h)}, o.rgb(), 0, 0, 0, 0, {.material = material}};
        if (!frame.submit(q)) return false;
        if (selected)
            for (auto pt : q.points)
                if (!frame.fill(pt.x - 3, pt.y - 3, 6, 6, 0xffa547)) return false;
        return true;
    }
};
}
