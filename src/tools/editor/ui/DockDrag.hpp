#pragma once

#include "Surface.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Editor {
enum class DockSite { Hierarchy, Project, Scene, Inspector, Bottom, Workspace, Count };

// Call beginFrame before routing input to panels. All rectangles and pointer
// edges are in the same logical coordinates as the outer editor surface.
class DockDrag {
  public:
    struct Drop {
        std::string id;
        DockSite site;
        std::string before;
        bool detach{};
    };

  private:
    struct Title {
        DockSite site;
        std::string id;
        Box box;
    };
    struct Destination {
        DockSite site{DockSite::Count};
        const Title* before{};
        const Title* last{};
    };
    static constexpr std::string_view names[]{"Hierarchy", "Project", "Scene", "Inspector", "Bottom", "Workspace"};
    std::array<Box, std::size_t(DockSite::Count)> areas_{};
    std::vector<Title> titles_;
    Box window_{};
    DockSite source_{};
    std::string id_, label_;
    float x_{}, y_{}, startX_{}, startY_{};
    bool start_{}, release_{}, dragging_{};

    void motion() {
        if (pressed() && (std::abs(x_ - startX_) >= 6 || std::abs(y_ - startY_) >= 6)) dragging_ = true;
    }
    Destination destination() const {
        Destination result;
        // A title can sit just outside its pane. Small panes take precedence
        // over a full-workspace preview when the drop targets overlap.
        for (const auto& tab : titles_) {
            if (!tab.box.contains(x_, y_)) continue;
            if (tab.id == id_) return {};
            result.site = tab.site;
            break;
        }
        if (result.site == DockSite::Count) {
            auto size = [](Box box) { return std::int64_t(box.w) * box.h; };
            for (std::size_t i = 0; i < areas_.size(); ++i) {
                const auto box = areas_[i];
                if (!box.contains(x_, y_)) continue;
                const auto current = result.site;
                if (current == DockSite::Count || size(box) < size(areas_[std::size_t(current)]))
                    result.site = DockSite(i);
            }
        }
        for (const auto& tab : titles_) {
            if (tab.site != result.site) continue;
            const Box b = tab.box;
            if (!result.last || b.x + b.w > result.last->box.x + result.last->box.w) result.last = &tab;
            if (tab.id.empty() || y_ < b.y || y_ >= b.y + b.h || x_ >= b.x + b.w * .5f) continue;
            if (!result.before || b.x < result.before->box.x) result.before = &tab;
        }
        if (result.before && result.before->id == id_) return {};
        return result;
    }
    void preview(Surface& ui, const Destination& to, bool detach) const {
        ui.cursor(window_, CursorShape::Hand);
        for (std::size_t i = 0; i < areas_.size(); ++i) {
            const Box b = areas_[i];
            if (b.w < 4 || b.h < 4) continue;
            const bool hot = to.site == DockSite(i);
            const unsigned color = hot ? Palette::focus : Palette::divider;
            ui.outline(b, color);
            if (hot) ui.outline({b.x + 1, b.y + 1, b.w - 2, b.h - 2}, color);
            // A maximized document can provide just the saved pane bounds.
            if (b.w >= 100 && b.h >= 40 &&
                std::ranges::none_of(titles_, [&](const auto& tab) { return tab.site == DockSite(i); })) {
                Box chip{b.x + (b.w - 94) / 2, b.y + (b.h - 24) / 2, 94, 24};
                ui.fill(chip, hot ? Palette::accent : Palette::surface);
                ui.outline(chip, color);
                ui.text(chip, names[i], Palette::text, true);
            }
        }
        if (to.last) {
            const Box anchor = (to.before ? to.before : to.last)->box;
            const int edge = anchor.x + (to.before ? 0 : anchor.w);
            const int x = std::clamp(edge - 1, 0, std::max(0, window_.w - 3));
            ui.fill({x, anchor.y, 3, anchor.h}, Palette::heading);
        }
        const std::string text = detach ? "Detach " + label_ : label_;
        const int w = std::min(window_.w, std::clamp(22 + 8 * int(text.size()), 76, 228));
        const int left = int(x_) + 13 + w <= window_.w ? int(x_) + 13 : int(x_) - w - 13;
        const int top = int(y_) + 43 <= window_.h ? int(y_) + 17 : int(y_) - 35;
        const int x = std::clamp(left, 0, window_.w - w);
        const int y = std::clamp(top, 0, std::max(0, window_.h - 26));
        Box badge{x, y, w, 26};
        ui.fill(badge, Palette::inset);
        ui.outline(badge, detach || to.site != DockSite::Count ? Palette::focus : Palette::divider);
        ui.text({x + 5, y, w - 10, 26}, text, Palette::heading, true);
    }

  public:
    bool pressed() const { return !id_.empty(); }
    bool dragging() const { return dragging_; }
    void cancel() {
        id_.clear();
        label_.clear();
        start_ = dragging_ = false;
    }
    void beginFrame(Surface& ui, bool blocked, const Window* window) {
        titles_.clear();
        areas_.fill({});
        const auto& m = ui.mouse;
        start_ = false;
        if (blocked || (ui.gestures.pressed & RightButton) || (window && window->isKeyPressed(Key::Escape)) ||
            (!m.down && !m.pressed && !m.released)) return cancel();
        window_ = {0, 0, std::max(ui.width, m.drawableWidth), std::max(ui.height, m.drawableHeight)};
        release_ = m.released && !m.down;
        x_ = release_ && m.hasEdgePositions ? m.releaseX : m.x;
        y_ = release_ && m.hasEdgePositions ? m.releaseY : m.y;
        if (m.pressed) {
            cancel();
            startX_ = m.hasEdgePositions ? m.pressX : m.x;
            startY_ = m.hasEdgePositions ? m.pressY : m.y;
            start_ = (m.hasEdgePositions ? m.pressInside : m.inside) && window_.contains(startX_, startY_);
        }
        motion();
    }
    void target(DockSite site, Box area) {
        if ((start_ || pressed()) && std::size_t(site) < areas_.size()) areas_[std::size_t(site)] = area;
    }
    void tab(DockSite site, std::string_view id, Box title, std::string_view label = {}) {
        if ((!start_ && !pressed()) || std::size_t(site) >= areas_.size() || title.w < 1 || title.h < 1) return;
        titles_.push_back({site, std::string(id), title});
        if (!start_ || !title.contains(startX_, startY_)) return;
        start_ = false;
        if (id.empty()) return;
        source_ = site;
        id_ = id;
        label_ = label.empty() ? id : label;
        motion();
    }
    std::optional<Drop> finish(Surface& ui) {
        start_ = false;
        if (!pressed()) return {};
        const bool detach = !window_.contains(x_, y_);
        const auto to = detach || !dragging_ ? Destination{} : destination();
        if (!release_) {
            if (dragging_) preview(ui, to, detach);
            return {};
        }
        std::optional<Drop> drop;
        if (dragging_ && (detach || to.site != DockSite::Count))
            drop = Drop{id_, detach ? source_ : to.site, to.before ? to.before->id : std::string{}, detach};
        cancel();
        return drop;
    }
};
} // namespace Editor
