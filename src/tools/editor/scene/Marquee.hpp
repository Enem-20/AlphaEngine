#pragma once
#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

namespace Editor {
class Marquee {
    bool active_{};
    int hit_{-1};
    float x_{}, y_{};
    std::vector<int> base_, preview_;
    std::vector<unsigned char> included_;

  public:
    bool active() const { return active_; }
    bool contains(int i) const { return unsigned(i) < included_.size() && included_[i]; }
    void cancel() {
        active_ = false;
        base_.clear();
        preview_.clear();
        included_.clear();
    }
    void begin(const auto& mouse, int hit, std::vector<int> base) {
        cancel();
        active_ = true;
        hit_ = hit;
        x_ = mouse.hasEdgePositions ? mouse.pressX : mouse.x;
        y_ = mouse.hasEdgePositions ? mouse.pressY : mouse.y;
        base_ = std::move(base);
    }
    void mergeInto(std::vector<int>& selection) {
        if (preview_.empty()) return;
        for (int i : selection)
            if (unsigned(i) < included_.size()) included_[i] = false;
        for (int i : preview_)
            if (included_[i]) selection.push_back(i);
        for (int i : preview_) included_[i] = true;
    }
    template<class Rect>
    std::optional<Rect> update(const auto& mouse, bool moving, Rect area, int count, auto visit, auto& selectGroup) {
        if (!active_) return {};
        preview_.clear();
        included_.clear();
        if (moving || (!mouse.down && !mouse.released)) {
            if (moving || !mouse.pressed) cancel();
            return {};
        }
        const bool release = !mouse.down && mouse.released;
        const float x = release && mouse.hasEdgePositions ? mouse.releaseX : mouse.x;
        const float y = release && mouse.hasEdgePositions ? mouse.releaseY : mouse.y;
        if (std::abs(x - x_) < 4 && std::abs(y - y_) < 4 && !(release && hit_ < 0)) {
            if (release) cancel();
            return {};
        }
        const auto [left, right] = std::minmax({x_, std::clamp(x, float(area.x), float(area.x + area.w))});
        const auto [top, bottom] = std::minmax({y_, std::clamp(y, float(area.y), float(area.y + area.h))});
        included_.resize(count);
        auto add = [&](int i) {
            if (unsigned(i) < included_.size() && !included_[i]) {
                included_[i] = true;
                preview_.push_back(i);
            }
        };
        for (int i : base_) add(i);
        int active = preview_.empty() ? -1 : preview_.back();
        visit(left, top, right, bottom, [&](int i) {
            add(i);
            active = i;
        });
        if (!release) return Rect{int(left), int(top), int(right-left), int(bottom-top)};
        selectGroup(std::move(preview_), active, active);
        cancel();
        return {};
    }
};
}
