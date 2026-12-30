#pragma once
#include "Surface.hpp"
#include <algorithm>
#include <cmath>
#include <span>
#include <vector>

namespace Editor {

enum class GraphDrop { None, Click, Release, Cancel };

// Use a single coordinate space (the canvas region) throughout the gesture.
class GraphDrag {
    float x_{}, y_{};
    bool active_{}, moved_{};
  public:
    void begin(const Surface& ui) {
        const auto& m = ui.mouse;
        x_ = m.hasEdgePositions ? m.pressX : m.x;
        y_ = m.hasEdgePositions ? m.pressY : m.y;
        active_ = true;
        moved_ = false;
    }
    bool active() const { return active_; }
    bool moved() const { return moved_; }
    void cancel() { active_ = moved_ = false; }
    // A short drag can start and end between two frames. Hit-test both
    // events in the same clipped region, independently of the live cursor.
    static PointerState edge(const Surface& ui, bool press) {
        auto m = ui.mouse;
        if (m.hasEdgePositions && (press ? m.pressed : m.released && !m.down)) {
            m.x = press ? m.pressX : m.releaseX;
            m.y = press ? m.pressY : m.releaseY;
            const auto pixel = ui.visible({int(std::floor(m.x)), int(std::floor(m.y)), 1, 1});
            m.inside = (press ? m.pressInside : m.releaseInside) && pixel.w && pixel.h;
        }
        return m;
    }
    static PointerState pressPointer(const Surface& ui) { return edge(ui, true); }
    static PointerState pointer(const Surface& ui) { return edge(ui, false); }
    GraphDrop update(const Surface& ui) {
        if (!active_) return GraphDrop::None;
        const auto m = pointer(ui);
        const bool up = m.released && !m.down;
        moved_ |= std::abs(m.x - x_) >= 3 || std::abs(m.y - y_) >= 3;
        if (m.down) return GraphDrop::None;
        active_ = false;
        if (m.pressed && !up && m.inside) return GraphDrop::Click;
        if (!up || !m.inside) return GraphDrop::Cancel;
        return moved_ ? GraphDrop::Release : GraphDrop::Click;
    }
};

// Graph IDs can be sparse. Keep a sorted set sized by the selection, never by
// the largest ID, and freeze its original contents for modifier drags and Esc.
class GraphSelection {
    std::vector<int> ids_, original_;
    int x_{}, y_{};
    bool active_{}, add_{}, toggle_{};
  public:
    bool active() const { return active_; }
    const auto& ids() const { return ids_; }
    bool contains(int id) const { return std::binary_search(ids_.begin(), ids_.end(), id); }
    int primary(int fallback = -1) const { return ids_.empty() ? fallback : ids_.back(); }
    void clear() {
        active_ = false;
        ids_.clear();
        original_.clear();
    }
    void only(int id) {
        clear();
        if (id >= 0) ids_.push_back(id);
    }
    void restore(std::span<const int> ids) {
        clear();
        ids_.assign(ids.begin(),ids.end());
        std::sort(ids_.begin(),ids_.end());
        ids_.erase(std::unique(ids_.begin(),ids_.end()),ids_.end());
    }
    void cancel() {
        if (!active_) return;
        ids_.swap(original_);
        original_.clear();
        active_ = false;
    }
    bool pick(int id, const Surface& ui) {
        cancel();
        auto it = std::lower_bound(ids_.begin(), ids_.end(), id);
        if (it != ids_.end() && *it == id) {
            if (ui.gestures.control) {
                ids_.erase(it);
                return false;
            }
        } else if (ui.gestures.shift || ui.gestures.control) ids_.insert(it, id);
        else only(id);
        return true;
    }
    void begin(const Surface& ui) {
        const auto& m = ui.mouse;
        x_ = int(m.hasEdgePositions ? m.pressX : m.x);
        y_ = int(m.hasEdgePositions ? m.pressY : m.y);
        active_ = true;
        toggle_ = ui.gestures.control;
        add_ = ui.gestures.shift || toggle_;
        original_ = ids_;
        if (!add_) ids_.clear();
    }
    bool update(Surface& ui, auto enumerate) {
        if (!active_) return false;
        const auto& m = ui.mouse;
        if (!m.down && !m.released && !m.pressed) { cancel(); return true; }
        const bool up = m.released && !m.down;
        const int x = int(up && m.hasEdgePositions ? m.releaseX : m.x);
        const int y = int(up && m.hasEdgePositions ? m.releaseY : m.y);
        Box rect{std::min(x_,x), std::min(y_,y), std::abs(x - x_), std::abs(y - y_)};
        ids_.clear();
        if (rect.w >= 4 || rect.h >= 4) {
            ++rect.w;
            ++rect.h;
            enumerate([&](int id, Box box) {
                const bool hit = box.x < rect.x + rect.w && box.y < rect.y + rect.h &&
                                 box.x + box.w > rect.x && box.y + box.h > rect.y;
                const bool old = add_ && std::binary_search(original_.begin(), original_.end(), id);
                if (toggle_ ? old != hit : old || hit) ids_.push_back(id);
            });
            std::sort(ids_.begin(), ids_.end());
            if (!up) ui.outline(rect, Palette::focus);
        } else if (add_) ids_ = original_;
        if (up) {
            active_ = false;
            original_.clear();
        }
        return true;
    }
};
}
