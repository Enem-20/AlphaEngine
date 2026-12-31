#pragma once

#include "SceneNavigation.hpp"
#include "SnapSteps.hpp"
#include "ColliderTool.hpp"

namespace Editor {
class TransformTool {
    static constexpr float rad = .01745329252f;
  public:
    enum class Mode { Move, Rotate, Scale, Collider };
    static bool sizing(Mode mode) { return mode == Mode::Scale || mode == Mode::Collider; }

  private:
    Mode mode_{Mode::Move};
    bool dragging_{}, moved_{}, gizmoEnabled_{true};
    int axis_{}, page_{}, index_{};
    std::uint64_t revision_{};
    float snapMove2D_{8.f}, snapMove3D_{.25f}, snapScale_{.1f};
    int snapRotation_{15};
    float x_{}, y_{}, cx_{}, cy_{};
    struct Member {
        int index, rootSlot;
        Transform original, changed;
    };
    Transform original_;
    std::vector<Member> roots_, branch_;
    bool captured_{};

  public:
    struct Point {
        float x{}, y{}, depth{};
        bool visible{};
    };

    static Point project(const Transform& eye, const Object& camera, Box view, Vec3 position) {
        const auto local = Alpha::Engine::Levels::Basis(eye.rotation).local(
            {position.x - eye.position.x, position.y - eye.position.y, position.z - eye.position.z});
        const float depth = -local.z;
        if (depth <= .01f)
            return {0, 0, depth, false};
        const float focal = view.h / (2 * std::tan(camera.cameraFov() * rad * .5f));
        return {view.x + view.w * .5f + local.x * focal / depth,
                view.y + view.h * .5f - local.y * focal / depth, depth, true};
    }

  private:
    static Vec3 axisVector(int axis) {
        return axis == 1 ? Vec3{1, 0, 0} : axis == 2 ? Vec3{0, 1, 0} : Vec3{0, 0, 1};
    }

    static Transform objectTransform(const Object& object) {
        auto value = object.placement().transform();
        if (!object.spatial())
            value.scale = {float(object.width), float(object.height), 1};
        return value;
    }

    static Box clip(Box box, Box area) {
        const int right = std::min(box.x + box.w, area.x + area.w);
        const int bottom = std::min(box.y + box.h, area.y + area.h);
        box.x = std::max(box.x, area.x);
        box.y = std::max(box.y, area.y);
        box.w = std::max(0, right - box.x);
        box.h = std::max(0, bottom - box.y);
        return box;
    }

    struct ProjectedAxis {
        Point pivot;
        Vec3 direction;
        float worldLength;
        Point endpoint;
    };
    ProjectedAxis projectedAxis(const Transform& eye, const Object& camera, Box view) const {
        const auto pivot = project(eye, camera, view, original_.position);
        const auto direction = axisVector(axis_);
        const float worldLength = pivot.depth * 60.f / view.h;
        const auto endpoint = project(
            eye, camera, view,
            {original_.position.x + direction.x * worldLength, original_.position.y + direction.y * worldLength,
             original_.position.z + direction.z * worldLength});
        return {pivot, direction, worldLength, endpoint};
    }

    static void rotationSegments(const Transform& eye, const Object& camera, Box view,
                                 Vec3 position, Point center, auto visit) {
        const float radius = center.depth * 50.f / view.h;
        const Alpha::Engine::Levels::Basis basis({});
        for (int axis = 1; axis <= 3; ++axis) {
            const Vec3 first = axis == 1 ? basis.up : basis.right;
            const Vec3 second = axis == 3 ? basis.up : basis.back;
            Point previous{};
            for (int i = 0; i <= 32; ++i) {
                const float angle = 6.2831853f * i / 32.f;
                const auto next = project(
                    eye, camera, view,
                    {position.x + radius * (first.x * std::cos(angle) + second.x * std::sin(angle)),
                     position.y + radius * (first.y * std::cos(angle) + second.y * std::sin(angle)),
                     position.z + radius * (first.z * std::cos(angle) + second.z * std::sin(angle))});
                if (i && previous.visible && next.visible)
                    visit(axis, previous, next);
                previous = next;
            }
        }
    }

    static std::pair<Point, Point> axisSegment(const Transform& eye, const Object& camera, Box view,
                                               Vec3 position, Point center, int axis) {
        const auto direction = axisVector(axis);
        const float length = center.depth * 60.f / view.h;
        auto end = project(eye, camera, view,
                           {position.x + direction.x * length, position.y + direction.y * length,
                            position.z + direction.z * length});
        if (!end.visible || std::hypot(end.x - center.x, end.y - center.y) < 14.f)
            end = {center.x + (axis == 1 ? 58.f : axis == 2 ? 0.f : -41.f),
                   center.y + (axis == 1 ? 0.f : axis == 2 ? -58.f : -41.f), center.depth, true};
        Point start{center.x + (end.x - center.x) * .15f, center.y + (end.y - center.y) * .15f, center.depth, true};
        return {start, end};
    }

    static void pixel(Surface& ui, Box area, float x, float y, unsigned color, int size = 3) {
        auto box = clip({int(std::lround(x)) - size / 2, int(std::lround(y)) - size / 2, size, size}, area);
        if (box.w && box.h)
            ui.fill(box, color);
    }

    static void line(Surface& ui, Box area, Point a, Point b, unsigned color, int size = 3) {
        const float distance = std::hypot(b.x - a.x, b.y - a.y);
        const int steps = std::max(1, int(std::ceil(distance / 3.f)));
        for (int i = 0; i <= steps; ++i) {
            const float t = float(i) / steps;
            pixel(ui, area, a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, color, size);
        }
    }

    static float segmentDistance(float x, float y, Point a, Point b) {
        const float dx = b.x - a.x, dy = b.y - a.y;
        const float length = dx * dx + dy * dy;
        const float t = length > 0 ? std::clamp(((x - a.x) * dx + (y - a.y) * dy) / length, 0.f, 1.f) : 0.f;
        return std::hypot(x - (a.x + t * dx), y - (a.y + t * dy));
    }

    static float scaleFactor(float delta, bool snap, float snapStep) {
        const float step = snap ? snapStep : .01f;
        return std::clamp(std::round((1.f + delta / 60.f) / step) * step, .01f, 100.f);
    }

    static int angle(float delta, int start, int step) {
        return int(std::remainder(start + std::round(delta / step) * step, 360.f));
    }

    void snapValue(bool spatial, float value) {
        if (mode_ == Mode::Rotate) snapRotation_ = int(value);
        else if (sizing(mode_)) snapScale_ = value;
        else if (spatial) snapMove3D_ = value;
        else snapMove2D_ = value;
    }

  public:
    Mode mode() const { return mode_; }
    void copySettings(const TransformTool& from) {
        cancel();
        mode_ = from.mode_;
        gizmoEnabled_ = from.gizmoEnabled_;
        snapMove2D_ = from.snapMove2D_;
        snapMove3D_ = from.snapMove3D_;
        snapScale_ = from.snapScale_;
        snapRotation_ = from.snapRotation_;
        axis_ = 0;
    }
    int activeAxis() const { return axis_; }
    bool gizmoEnabled() const { return gizmoEnabled_; }
    bool rotating() const { return mode_ == Mode::Rotate; }
    bool dragging() const { return dragging_; }
    int snapMove2D() const { return int(snapMove2D_); }
    float snapMove3D() const { return snapMove3D_; }
    void toggleGizmo() {
        gizmoEnabled_ = !gizmoEnabled_;
        axis_ = 0;
        cancel();
    }
    SnapSteps snapSteps(bool spatial) const {
        if (mode_ == Mode::Rotate) return SnapSteps::from<SnapSteps::rotation>(float(snapRotation_));
        if (sizing(mode_)) return SnapSteps::from<SnapSteps::scale>(snapScale_);
        return spatial ? SnapSteps::from<SnapSteps::world>(snapMove3D_) : SnapSteps::from<SnapSteps::canvas>(snapMove2D_);
    }
    void chooseSnap(bool spatial, int index) {
        auto steps = snapSteps(spatial).steps;
        if (index >= 0 && index < int(steps.size())) snapValue(spatial, steps[index].value);
    }
    void adjustSnap(bool spatial, int direction) {
        chooseSnap(spatial, snapSteps(spatial).index + (direction > 0 ? 1 : -1));
    }
    std::string_view snapLabel(bool spatial) const {
        auto list = snapSteps(spatial);
        return list.labels[list.index];
    }
    void cancel() { dragging_ = moved_ = false; }
    static std::vector<int> transformOwners(Links& links, const std::vector<Object>& objects,
                                            std::vector<int> selected, bool spatial) {
        std::erase_if(selected, [&](int i) { return objects[i].spatial() != spatial; });
        for (int i : links.order) {
            int& parent = links.parents[i];
            if (parent >= 0 && objects[parent].spatial() != objects[i].spatial()) parent = -1;
        }
        return links.branchOwners(selected);
    }
    void setMode(Mode mode) {
        cancel();
        mode_ = mode;
        if (mode == Mode::Collider) gizmoEnabled_ = true;
        axis_ = 0;
    }
    void rotate(bool enabled) {
        setMode(enabled ? Mode::Rotate : Mode::Move);
    }
    void axis(int value) {
        if (!dragging_) axis_ = axis_ == value ? 0 : value;
    }
    void selectAxis(int value) {
        if (!dragging_)
            axis_ = value;
    }
    void controls(Surface& ui, int x, int y, bool allowScale = true) {
        if (ui.button({x, y, 38, 22}, "Move", mode_ == Mode::Move))
            setMode(Mode::Move);
        if (ui.button({x + 40, y, 42, 22}, "Rotate", mode_ == Mode::Rotate))
            setMode(Mode::Rotate);
        if (ui.button({x + 84, y, 38, 22}, "Scale", mode_ == Mode::Scale, allowScale))
            setMode(Mode::Scale);
        if (ui.button({x + 124, y, 48, 22}, "Gizmo", gizmoEnabled_))
            toggleGizmo();
    }
    void begin(Document& doc, float x, float y, float cx = 0, float cy = 0) {
        auto& e = doc.edit;
        if (!e.object() || e.object()->parts.legacyCamera) return;
        page_ = e.page;
        index_ = e.index;
        revision_ = doc.revision();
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
        float scale = 2 * d * std::tan(camera.cameraFov() * rad * .5f) / std::max(1, view.h);
        return basis.shift(p, (x - view.x - view.w * .5f) * scale, (view.y + view.h * .5f - y) * scale, -d);
    }
    static Vec3 projectToFloor(Transform eye, const Object& camera, Box frame, float x, float y, Vec3 pivot) {
        auto p = TransformTool::point(eye, camera, frame, x, y, pivot);
        const auto ray = Physics::query::sub(p, eye.position);
        const float t = std::abs(ray.y) > .0001f ? (pivot.y - eye.position.y) / ray.y : 0;
        // In a head-on view the floor projects to a single line. Use the
        // screen plane at the pivot depth until the camera is tilted again.
        if (t > .001f && t < 100) return Physics::query::add(eye.position, Physics::query::mul(ray, t));
        return p;
    }

    static Vec3 dragPoint(const Transform& eye, const Object& camera, Box frame, Vec3 initial,
                          float x, float y, float mx, float my, bool vertical, auto snap) {
        auto next = initial;
        if (vertical) {
            const auto depth = project(eye, camera, frame, initial).depth;
            const float units = 2 * depth * std::tan(camera.cameraFov() * Levels::Basis::rad * .5f) / frame.h;
            next.y = snap(initial.y + (y - my) * units);
        } else {
            const auto a = projectToFloor(eye, camera, frame, x, y, initial);
            const auto b = projectToFloor(eye, camera, frame, mx, my, initial);
            next = {snap(initial.x + b.x - a.x), snap(initial.y + b.y - a.y), snap(initial.z + b.z - a.z)};
        }
        return next;
    }
    void update(Document& doc, const PointerState& mouse, bool snap, Box view, Transform eye = {},
                float canvasScale = 1.f, bool transient = false) {
        auto& edit = doc.edit;
        if (!dragging_) return;
        if ((!mouse.down && !mouse.released) || edit.page != page_ || edit.index != index_ ||
            revision_ != doc.revision() || !edit.object()) {
            cancel();
            return;
        }
        if (mouse.released) dragging_ = false;
        const float dx = mouse.x - x_, dy = mouse.y - y_;
        if (!moved_ && std::abs(dx) + std::abs(dy) < 3) return;
        auto& scene = edit.scene();
        const bool spatial = edit.object()->spatial();
        if (mode_ == Mode::Collider) {
            if (!captured_) {
                original_ = objectTransform(*edit.object());
                original_.scale = ColliderTool::size(*edit.object());
                captured_ = true;
            }
            float delta = !axis_ ? (dx - dy) * .70710678f : axis_ == 1 ? dx : -dy;
            if (spatial && axis_ && view.h && scene.camera() >= 0) {
                const auto& camera = scene.objects[scene.camera()];
                const auto [pivot, end] = axisSegment(eye, camera, view, original_.position,
                    project(eye, camera, view, original_.position), axis_);
                const float px = end.x - pivot.x, py = end.y - pivot.y;
                const float length = std::hypot(px, py);
                if (length > 2.f) delta = (dx * px + dy * py) / length;
            }
            ColliderTool::resize(*edit.object(), original_.scale, axis_, scaleFactor(delta, snap, snapScale_), [&] {
                if (moved_) return;
                doc.store("Resize collider " + edit.object()->name);
                revision_ = doc.revision();
                moved_ = true;
            });
            return;
        }
        if (!captured_) {
            original_ = objectTransform(*edit.object());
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
            auto owners = transformOwners(links, scene.objects, std::move(selected), spatial);
            for (int i : links.order) {
                const int root = owners[i];
                if (root < 0) continue;
                if (root == i) {
                    owners[i] = int(roots_.size());
                    roots_.push_back({i, owners[i], objectTransform(scene.objects[i]), {}});
                } else {
                    branch_.push_back({i, owners[root], objectTransform(scene.objects[i]), {}});
                }
            }
            captured_ = true;
        }
        auto next = original_;
        auto& r = next.rotation;
        if (mode_ == Mode::Rotate) {
            if (!spatial) {
                auto delta = std::atan2(mouse.y - cy_, mouse.x - cx_) - std::atan2(y_ - cy_, x_ - cx_);
                if (std::hypot(x_ - cx_, y_ - cy_) < 5) delta = dx * rad;
                r.z = angle(delta / rad, int(r.z), snap ? snapRotation_ : 1);
            } else {
                if (axis_ == 0 || axis_ == 1)
                    r.x = angle((axis_ ? dx - dy : -dy) * .5f, int(r.x), snap ? snapRotation_ : 1);
                if (axis_ == 0 || axis_ == 2)
                    r.y = angle((axis_ ? dx - dy : dx) * .5f, int(r.y), snap ? snapRotation_ : 1);
                if (axis_ == 3)
                    r.z = angle((dx - dy) * .5f, int(r.z), snap ? snapRotation_ : 1);
            }
        } else if (mode_ == Mode::Scale) {
            if (!spatial) {
                float factor = axis_ == 1   ? scaleFactor(dx, snap, snapScale_)
                               : axis_ == 2 ? scaleFactor(-dy, snap, snapScale_)
                                            : scaleFactor((dx - dy) * .70710678f, snap, snapScale_);
                if (axis_ == 1)
                    next.scale.x *= factor;
                else if (axis_ == 2)
                    next.scale.y *= factor;
                else {
                    next.scale.x *= factor;
                    next.scale.y *= factor;
                }
            } else if (axis_ == 0) {
                const float factor = scaleFactor((dx - dy) * .70710678f, snap, snapScale_);
                next.scale.x *= factor;
                next.scale.y *= factor;
                next.scale.z *= factor;
            } else {
                const auto& camera = scene.objects[scene.camera()];
                const auto [pivot, direction, worldLength, endpoint] = projectedAxis(eye, camera, view);
                const float px = endpoint.x - pivot.x, py = endpoint.y - pivot.y;
                const float length = std::hypot(px, py);
                const float delta = length > 2.f ? (dx * px + dy * py) / length : dx - dy;
                const float factor = scaleFactor(delta, snap, snapScale_);
                if (axis_ == 1)
                    next.scale.x *= factor;
                else if (axis_ == 2)
                    next.scale.y *= factor;
                else
                    next.scale.z *= factor;
            }
            if (!spatial) {
                next.scale.x = std::clamp(std::round(next.scale.x), 1.f, 10000.f);
                next.scale.y = std::clamp(std::round(next.scale.y), 1.f, 10000.f);
            }
        } else if (!spatial) {
            float moveX = dx / std::max(canvasScale, .0001f);
            float moveY = dy / std::max(canvasScale, .0001f);
            if (axis_ == 1)
                moveY = 0;
            else if (axis_ == 2)
                moveX = 0;
            const float step = snap ? snapMove2D_ : 1.f;
            next.position.x += std::round(moveX / step) * step;
            next.position.y += std::round(moveY / step) * step;
        } else {
            const auto& camera = scene.objects[scene.camera()];
            if (axis_ == 0) {
                auto a = point(eye, camera, view, x_, y_, original_.position);
                auto b = point(eye, camera, view, mouse.x, mouse.y, original_.position);
                const float step = snap ? snapMove3D_ : .01f;
                auto move = [&](float delta) { return std::round(delta / step) * step; };
                if (std::abs(dx) + std::abs(dy) < 3) b = a;
                next.position.x += move(b.x - a.x);
                next.position.y += move(b.y - a.y);
                next.position.z += move(b.z - a.z);
            } else {
                const auto [pivot, direction, worldLength, endpoint] = projectedAxis(eye, camera, view);
                float px = endpoint.x - pivot.x, py = endpoint.y - pivot.y;
                float length = std::hypot(px, py);
                if (length < 2.f) {
                    px = axis_ == 1 ? 58.f : axis_ == 2 ? 0.f : -41.f;
                    py = axis_ == 1 ? 0.f : axis_ == 2 ? -58.f : -41.f;
                    length = std::hypot(px, py);
                }
                const float amount = (dx * px + dy * py) / (length * length) * worldLength;
                next.position.x += direction.x * amount;
                next.position.y += direction.y * amount;
                next.position.z += direction.z * amount;
                if (snap) {
                    const float step = snapMove3D_;
                    next.position.x = original_.position.x + std::round((next.position.x - original_.position.x) / step) * step;
                    next.position.y = original_.position.y + std::round((next.position.y - original_.position.y) / step) * step;
                    next.position.z = original_.position.z + std::round((next.position.z - original_.position.z) / step) * step;
                }
            }
        }
        if (Alpha::Engine::Levels::same(next, objectTransform(*edit.object()))) return;
        auto allowed = [spatial, &scene](int index, const Transform& transform) {
            const auto& object = scene.objects[index];
            const auto p = transform.position;
            if (spatial) {
                if (std::abs(p.x) > 1000 || std::abs(p.y) > 1000 || std::abs(p.z) > 1000)
                    return false;
                if (object.parts.legacyCamera)
                    return true;
                const float dimensions[] = {object.width * .01f, object.height * .01f,
                                            std::max(1, object.depth) * .01f};
                const float scales[] = {transform.scale.x, transform.scale.y, transform.scale.z};
                for (int axis = 0; axis < 3; ++axis)
                    if (!std::isfinite(scales[axis]) || scales[axis] < dimensions[axis] * .0001f ||
                        scales[axis] > dimensions[axis] * 10000.f)
                        return false;
                return true;
            }
            return p.x >= -.49f && p.x <= scene.canvasWidth + .49f && p.y >= -.49f &&
                   p.y <= scene.canvasHeight + .49f && transform.scale.x >= 1 && transform.scale.x <= 10000 &&
                   transform.scale.y >= 1 && transform.scale.y <= 10000;
        };
        if (!allowed(index_, next)) return;
        for (auto& root : roots_) {
            root.changed = root.original;
            if (root.index == index_) {
                root.changed = next;
                continue;
            }
            Alpha::Engine::Levels::follow(root.changed, original_, next);
            if (!allowed(root.index, root.changed)) return;
        }
        for (auto& child : branch_) {
            const auto& root = roots_[child.rootSlot];
            child.changed = child.original;
            Alpha::Engine::Levels::follow(child.changed, root.original, root.changed);
            if (!allowed(child.index, child.changed)) return;
        }
        if (!moved_ && !transient) {
            const char* action = mode_ == Mode::Move ? "Move " : mode_ == Mode::Rotate ? "Rotate " : "Scale ";
            doc.store(std::string(action) + edit.object()->name);
            revision_ = doc.revision();
        }
        moved_ = true;
        auto pose = [spatial](Object& obj, const Transform& t) {
            float scale = spatial ? 100.f : 1.f;
            obj.x = std::lround(t.position.x * scale);
            obj.y = std::lround(t.position.y * scale);
            obj.z = std::lround(t.position.z * scale);
            obj.rx = std::lround(t.rotation.x);
            obj.ry = std::lround(t.rotation.y);
            obj.rz = std::lround(t.rotation.z);
            if (!spatial) {
                obj.width = std::clamp(int(std::lround(t.scale.x)), 1, 10000);
                obj.height = std::clamp(int(std::lround(t.scale.y)), 1, 10000);
            } else if (obj.parts.legacyCamera == false) {
                obj.scaleX = std::clamp(t.scale.x / (obj.width * .01f), .0001f, 10000.f);
                obj.scaleY = std::clamp(t.scale.y / (obj.height * .01f), .0001f, 10000.f);
                obj.scaleZ = std::clamp(t.scale.z / (obj.depth * .01f), .0001f, 10000.f);
            }
        };
        for (const auto& root : roots_)
            pose(scene.objects[root.index], root.changed);
        for (const auto& child : branch_)
            pose(scene.objects[child.index], child.changed);
    }

    static int hit2D(float x, float y, float cx, float cy, float radius, Mode mode) {
        if (mode == Mode::Rotate)
            return std::abs(std::hypot(x - cx, y - cy) - radius) <= 8.f ? 3 : -1;
        if (std::hypot(x - cx, y - cy) <= 9.f)
            return 0;
        const Point xEnd{cx + 58.f, cy}, yEnd{cx, cy - 58.f};
        if (sizing(mode)) {
            if (std::hypot(x - xEnd.x, y - xEnd.y) <= 10.f)
                return 1;
            if (std::hypot(x - yEnd.x, y - yEnd.y) <= 10.f)
                return 2;
        } else {
            if (segmentDistance(x, y, {cx + 8.f, cy}, xEnd) <= 7.f)
                return 1;
            if (segmentDistance(x, y, {cx, cy - 8.f}, yEnd) <= 7.f)
                return 2;
        }
        return -1;
    }

    static void draw2D(Surface& ui, Box view, float cx, float cy, float radius, Mode mode, int activeAxis) {
        constexpr unsigned red = Palette::axisX, green = Palette::axisY, white = 0xffffff;
        if (mode == Mode::Rotate) {
            Point previous{cx + radius, cy};
            for (int i = 1; i <= 48; ++i) {
                const float angle = 6.2831853f * i / 48.f;
                Point next{cx + std::cos(angle) * radius, cy + std::sin(angle) * radius};
                line(ui, view, previous, next, activeAxis == 3 ? white : Palette::axisZ, 3);
                previous = next;
            }
            pixel(ui, view, cx, cy, white, 8);
            return;
        }
        const Point center{cx, cy}, xEnd{cx + 58.f, cy}, yEnd{cx, cy - 58.f};
        line(ui, view, {cx + 8.f, cy}, xEnd, activeAxis == 1 ? white : red, 4);
        line(ui, view, {cx, cy - 8.f}, yEnd, activeAxis == 2 ? white : green, 4);
        if (sizing(mode)) {
            pixel(ui, view, xEnd.x, xEnd.y, activeAxis == 1 ? white : red, 10);
            pixel(ui, view, yEnd.x, yEnd.y, activeAxis == 2 ? white : green, 10);
        } else {
            line(ui, view, xEnd, {xEnd.x - 8, xEnd.y - 5}, activeAxis == 1 ? white : red, 3);
            line(ui, view, xEnd, {xEnd.x - 8, xEnd.y + 5}, activeAxis == 1 ? white : red, 3);
            line(ui, view, yEnd, {yEnd.x - 5, yEnd.y + 8}, activeAxis == 2 ? white : green, 3);
            line(ui, view, yEnd, {yEnd.x + 5, yEnd.y + 8}, activeAxis == 2 ? white : green, 3);
        }
        pixel(ui, view, center.x, center.y, white, 9);
    }

    static int hit3D(float x, float y, const Object& object, const Transform& eye, const Object& camera, Box view,
                     Mode mode) {
        const auto position = centerPosition(object);
        const auto center = project(eye, camera, view, position);
        if (!center.visible)
            return -1;
        if (mode == Mode::Rotate) {
            float best = 8.f;
            int hitAxis = -1;
            rotationSegments(eye, camera, view, position, center, [&](int axis, Point a, Point b) {
                const float distance = segmentDistance(x, y, a, b);
                if (distance < best) {
                    best = distance;
                    hitAxis = axis;
                }
            });
            return hitAxis;
        }
        if (std::hypot(x - center.x, y - center.y) <= 9.f)
            return 0;
        for (int axis = 1; axis <= 3; ++axis) {
            auto [start, end] = axisSegment(eye, camera, view, position, center, axis);
            const float distance = sizing(mode) ? std::hypot(x - end.x, y - end.y)
                                                       : segmentDistance(x, y, start, end);
            if (distance <= (sizing(mode) ? 10.f : 7.f))
                return axis;
        }
        return -1;
    }

    static Vec3 centerPosition(const Object& object) {
        return object.placement().transform().position;
    }

    static Box marker(float x, float y) {
        return {int(std::lround(x)) - 6, int(std::lround(y)) - 6, 13, 13};
    }
    static Box marker(const Object& object, const Transform& eye, const Object& camera, Box frame) {
        auto point = project(eye, camera, frame, centerPosition(object));
        if (!point.visible || !frame.contains(point.x, point.y)) return {};
        return marker(point.x, point.y);
    }
    static void drawMarker(Surface& ui, Box area, Box box, bool selected) {
        if (!box.w) return;
        unsigned color = selected ? Palette::activeHandle : Palette::handle;
        auto mark = [&](Box rect) {
            auto part = clip(rect, area);
            if (part.w && part.h) ui.fill(part, color);
        };
        mark({box.x, box.y + 5, 13, 3});
        mark({box.x + 5, box.y, 3, 13});
    }

    static void collider3D(GameFrame& frame, Box view, const Object& object, const Transform& eye, const Object& camera) {
        ColliderTool::draw(frame, view, object, [&](Vec3 v) { return project(eye, camera, view, v); });
    }
    static void collider2D(GameFrame& frame, Box view, const Object& object, float x, float y, float scale) {
        ColliderTool::draw(frame, view, object, [&](Vec3 v) {
            return Point{x + v.x * scale, y + v.y * scale, 0, true};
        });
    }
    static void draw3D(Surface& ui, Box view, const Object& object, const Transform& eye, const Object& camera,
                       Mode mode, int activeAxis) {
        constexpr unsigned colors[] = {0xffffff, Palette::axisX, Palette::axisY, Palette::axisZ};
        const auto position = centerPosition(object);
        const auto center = project(eye, camera, view, position);
        if (!center.visible)
            return;
        if (mode == Mode::Rotate) {
            rotationSegments(eye, camera, view, position, center, [&](int axis, Point a, Point b) {
                line(ui, view, a, b, activeAxis == axis ? 0xffffff : colors[axis], 3);
            });
            pixel(ui, view, center.x, center.y, 0xffffff, 8);
            return;
        }
        for (int axis = 1; axis <= 3; ++axis) {
            auto [start, end] = axisSegment(eye, camera, view, position, center, axis);
            line(ui, view, start, end, activeAxis == axis ? 0xffffff : colors[axis], 4);
            if (sizing(mode)) {
                pixel(ui, view, end.x, end.y, activeAxis == axis ? 0xffffff : colors[axis], 10);
            } else {
                const float angle = std::atan2(end.y - center.y, end.x - center.x);
                for (float side : {-.55f, .55f})
                    line(ui, view, end,
                         {end.x - 9 * std::cos(angle + side), end.y - 9 * std::sin(angle + side), center.depth, true},
                         activeAxis == axis ? 0xffffff : colors[axis], 3);
            }
        }
        pixel(ui, view, center.x, center.y, activeAxis == 0 ? 0xffffff : colors[0], 9);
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
        Document scaled(file);
        auto& scaledScene = scaled.edit.scene();
        const int scaledFirst = scaledScene.append({"First", "Rectangle", 100, 100, 80, 40, "#ffffff"});
        const int scaledSecond = scaledScene.append({"Second", "Rectangle", 200, 100, 80, 40, "#ffffff"});
        scaled.edit.select({scaledFirst, scaledSecond}, scaledFirst);
        TransformTool scaleTool;
        scaleTool.setMode(Mode::Scale);
        scaleTool.adjustSnap(false, 1);
        if (scaleTool.snapLabel(false) != "25%")
            return fail("Scale snap step adjustment failed");
        scaleTool.toggleGizmo();
        if (scaleTool.gizmoEnabled())
            return fail("Gizmo toggle failed");
        scaleTool.toggleGizmo();
        scaleTool.selectAxis(1);
        scaleTool.begin(scaled, 0, 0);
        scaleTool.update(scaled, {.x = 60, .y = 0, .released = true}, false, {0, 0, 800, 600});
        if (scaledScene.objects[scaledFirst].width != 160 || scaledScene.objects[scaledSecond].width != 160 ||
            scaledScene.objects[scaledSecond].x != 300 || scaledScene.objects[scaledFirst].height != 40)
            return fail("2D group scaling failed");
        Document colliders(file);
        auto& edit = colliders.edit;
        auto hero = edit.scene().append({"Hero", "Rectangle", 80, 80, 32, 48, "#ffffff"});
        edit.select({hero}, hero);
        edit.object()->components.push_back({"RigidBody2D", {{"capsule", 1}}});
        TransformTool shape;
        shape.setMode(Mode::Collider);
        shape.selectAxis(1);
        shape.begin(colliders, 0, 0);
        shape.update(colliders, {.x = 20, .y = 0, .down = true}, false, {0, 0, 600, 400});
        shape.update(colliders, {.x = 60, .y = 0, .released = true}, false, {0, 0, 600, 400});
        if (ColliderTool::size(*edit.object()).x != 64 || edit.object()->width != 32)
            return fail("Collider resize changed the sprite or ignored the handle");
        GameFrame frame;
        frame.begin();
        collider2D(frame, {0, 0, 600, 400}, *edit.object(), 0, 0, 1);
        if (!frame.frame().count) return fail("Missing collider outline");
        colliders.undo();
        if (edit.object()->components.size() != 1 || ColliderTool::size(*edit.object()).x != 32)
            return fail("Undo failed to restore linked collider dimensions");
        colliders.undo(true);
        if (ColliderTool::size(*edit.object()).x != 64) return fail("Redo lost collider dimensions");
        auto actor = edit.scene().append({"Actor", "Cube", 0, 0, 100, 100, "#ffffff"});
        edit.select({actor}, actor);
        edit.object()->components.emplace_back("CharacterController3D");
        shape.begin(colliders, 0, 0);
        shape.update(colliders, {.x = 60, .y = 0, .released = true}, false, {0, 0, 600, 400});
        auto size = ColliderTool::size(*edit.object());
        if (std::abs(size.x - 1.4f) > .001f || size.x != size.z || size.y != 1.8f ||
            edit.object()->components.size() != 1 || edit.object()->scaleX != 1)
            return fail("Character collider handle did not update radius independently");
        return {};
    }
    static Box canvasBounds(const Object& o, float x, float y, float scale, const SpriteClip* sprite) {
        const float c = std::cos(o.rz * rad), s = std::sin(o.rz * rad);
        if (sprite) {
            const float u = (.5f - sprite->settings.pivotX * .001f) * o.width * scale;
            const float v = (.5f - sprite->settings.pivotY * .001f) * o.height * scale;
            x += c * u - s * v;
            y += s * u + c * v;
        }
        const float w = (std::abs(c) * o.width + std::abs(s) * o.height) * scale;
        const float h = (std::abs(s) * o.width + std::abs(c) * o.height) * scale;
        return {int(std::floor(x - w * .5f)), int(std::floor(y - h * .5f)),
                int(std::ceil(w)), int(std::ceil(h))};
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
                if (!frame.fill(int(x+c*u-s*v)-3,int(y+s*u+c*v)-3,6,6,Palette::activeHandle)) return false;
            }
        return frame.fill(int(x)-3,int(y)-3,6,6,Palette::handle);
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
                if (!frame.fill(pt.x - 3, pt.y - 3, 6, 6, Palette::activeHandle)) return false;
        return true;
    }
};
}
