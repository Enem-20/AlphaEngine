#pragma once

#include "Project.hpp"
#include "Surface.hpp"
#include "../core/Time.hpp"
#include <set>

namespace Editor {
class ObjectTree {
    struct Row {
        int index, depth;
        bool branch;
    };
    std::vector<Row> rows_;
    Links links_;
    std::set<int> folded_;
    int page_{-1}, selected_{-1}, drag_{-1}, scroll_{};
    int visible_{1}, scrollGrab_{-1};
    int deferredOwner_{};
    std::uint64_t revision_{};
    float grabX_{}, grabY_{};
    bool moving_{}, refresh_{true};
    std::uint64_t nextScroll_{};
    int scrollbar(Surface& ui, int width) {
        const int total = int(rows_.size());
        const int overflow = total - visible_;
        scroll_ = std::clamp(scroll_, 0, std::max(0, overflow));
        if (overflow <= 0) return width;
        Box track{width - 10, 96, 10, visible_ * 22};
        const int height = std::max(16, track.h * visible_ / total);
        const int range = track.h - height;
        auto top = [&] { return track.y + scroll_ * range / overflow; };
        if (ui.click(track)) {
            const int offset = int(ui.mouse.y) - top();
            scrollGrab_ = offset >= 0 && offset < height ? offset : height / 2;
        }
        if (scrollGrab_ >= 0) {
            const int delta = std::clamp(int(ui.mouse.y) - track.y - scrollGrab_, 0, range);
            scroll_ = (delta * overflow + range / 2) / range;
        }
        ui.fill({track.x + 2, top(), 6, height}, ui.hover(track) || scrollGrab_ >= 0 ? Palette::accent : Palette::muted);
        return track.x;
    }
    void rebuild(const Scene& scene, int hiddenId) {
        refresh_ = false;
        rows_.clear();
        const int size = int(scene.objects.size());
        std::vector<int> first(size + 1, -1), next(size, -1);
        for (int i = size - 1; i >= 0; --i) {
            if (scene.objects[i].id == hiddenId) continue;
            auto& head = first[links_.parents[i] + 1];
            next[i] = head;
            head = i;
        }
        int depth = 0;
        for (int i = first[0]; i >= 0;) {
            const int child = first[i + 1];
            rows_.push_back({i, depth, child >= 0});
            if (child >= 0 && !folded_.contains(scene.objects[i].id)) {
                i = child;
                ++depth;
                continue;
            }
            while (i >= 0 && next[i] < 0) {
                i = links_.parents[i];
                --depth;
            }
            if (i >= 0)
                i = next[i];
        }
    }

  public:
    int navigate(const Selection& edit, Alpha::Engine::Key key) {
        auto i = std::ranges::find(rows_, edit.index, &Row::index);
        if (rows_.empty()) return -1;
        if (i == rows_.end()) return rows_.front().index;
        if (key == Alpha::Engine::Key::PageUp || key == Alpha::Engine::Key::PageDown) {
            const int step = key == Alpha::Engine::Key::PageUp ? -visible_ : visible_;
            return rows_[std::clamp(int(i - rows_.begin()) + step, 0, int(rows_.size()) - 1)].index;
        }
        if (key == Alpha::Engine::Key::Up) return i == rows_.begin() ? i->index : std::prev(i)->index;
        if (key == Alpha::Engine::Key::Down) return std::next(i) == rows_.end() ? i->index : std::next(i)->index;
        const auto id = edit.data.scenes[edit.page].objects[i->index].id;
        if (key == Alpha::Engine::Key::Left) {
            if (i->branch && !folded_.contains(id)) {
                folded_.insert(id);
                refresh_ = true;
            } else if (links_.parents[i->index] >= 0) return links_.parents[i->index];
        } else if (i->branch) {
            if (folded_.erase(id)) refresh_ = true;
            else if (std::next(i) != rows_.end()) return std::next(i)->index;
        }
        return i->index;
    }
    void cancel() {
        drag_ = -1;
        deferredOwner_ = 0;
        scrollGrab_ = -1;
        moving_ = false;
    }
    void reset() {
        cancel();
        refresh_ = true;
        page_ = -1;
    }
    // An active drag outside the hierarchy exposes a scene ID to the inspector.
    int draw(Surface& ui, int width, int bottom, Document& doc, bool edit, auto&& select, auto&& context,
             auto&& attach, int rootIndex = -1, int hiddenId = -1, bool readOnly = false, bool references = false) {
        auto& scene = doc.edit.scene();
        const int count = int(scene.objects.size());
        bool changed = revision_ != doc.revision() || page_ != doc.edit.page ||
                       int(links_.parents.size()) != count;
        if (page_ != doc.edit.page) {
            folded_.clear();
            scroll_ = 0;
            page_ = doc.edit.page;
        }
        bool reveal = changed || selected_ != doc.edit.index;
        if (changed || ((readOnly || (!edit && !deferredOwner_)) && drag_ >= 0) ||
            (deferredOwner_ && (!doc.edit.object() || doc.edit.object()->id != deferredOwner_)))
            cancel();
        if (changed) {
            if (!links_.resolve(scene.objects))
                return 0;
            revision_ = doc.revision();
            refresh_ = true;
        }
        if (reveal && doc.edit.object()) {
            for (int i = links_.parents[doc.edit.index]; i >= 0; i = links_.parents[i])
                refresh_ |= folded_.erase(scene.objects[i].id) > 0;
        }
        selected_ = doc.edit.index;
        if (refresh_)
            rebuild(scene, hiddenId);
        const int n = visible_ = std::max(1, (bottom - 124) / 22);
        if (reveal && selected_ >= 0) {
            auto found = std::ranges::find(rows_, selected_, &Row::index);
            if (found != rows_.end()) {
                int pos = int(found - rows_.begin());
                scroll_ = std::clamp(scroll_, pos - n + 1, pos);
            }
        }
        ui.fill({0, 40, width, bottom - 40}, Palette::panel);
        ui.text({10, 40, width - 50, 26}, "Hierarchy");
        const bool button = ui.button({width - 32, 42, 26, 22}, "+", false, edit);
        Box root{0, 70, width, 25};
        const auto& mouse = ui.mouse;
        scroll_ += ui.scroll({0, 40, width, bottom - 40});
        if (drag_ >= 0 && (mouse.down || mouse.released) &&
            (std::abs(mouse.x - grabX_) > 4 || std::abs(mouse.y - grabY_) > 4))
            moving_ = true;
        if (moving_ && ui.hover({0, 96, width, bottom - 96}) && ticks() >= nextScroll_) {
            if (mouse.y < 108)
                --scroll_;
            else if (mouse.y > bottom - 40)
                ++scroll_;
            nextScroll_ = ticks() + 120;
        }
        const int rowWidth = scrollbar(ui, width);
        const bool menu = edit && (ui.gestures.pressed & Editor::RightButton) && ui.hover({0, 70, rowWidth, bottom - 70});
        int clicked = -1;
        int target = -2;
        if (moving_ && (ui.hover(root) || ui.hover({0, 96, rowWidth, bottom - 124})))
            target = -1;
        const bool reparenting = moving_ && edit && drag_ != rootIndex;
        ui.fill(root, reparenting && ui.hover(root) ? Palette::accent : Palette::surface);
        ui.text({11, 70, width - 18, 25}, reparenting ? "Move to root" : scene.name, Palette::text);
        if (ui.click(root))
            select(-1, false, false, {});
        const auto movingSelection = doc.edit.selection();
        std::vector<int> roots;
        if (reparenting) {
            if (deferredOwner_) roots.push_back(drag_);
            else roots = links_.roots(movingSelection);
        }
        for (int k = scroll_; k < std::min(int(rows_.size()), scroll_ + n); ++k) {
            auto [i, depth, branch] = rows_[k];
            auto& item = scene.objects[i];
            int indent = std::min(depth * 16, std::max(0, rowWidth - 100));
            Box row{0, 96 + (k - scroll_) * 22, rowWidth, 22};
            bool hovered = ui.hover(row);
            if (hovered) clicked = i;
            if (moving_ && hovered)
                target = i;
            const bool selected = std::ranges::contains(movingSelection, i);
            if (selected || hovered)
                ui.fill(row, doc.edit.index == i ? Palette::accent : selected ? Palette::selection : Palette::hover);
            if (depth)
                ui.fill({indent - 4, row.y, 1, 22}, Palette::divider);
            Box arrow{indent + 2, row.y, 19, 22};
            if (branch)
                ui.text(arrow, folded_.contains(item.id) ? ">" : "v", Palette::secondary, true);
            ui.rawFill({indent + 24, row.y + 6, 10, 10}, item.rgb());
            ui.text({indent + 41, row.y, rowWidth - 45 - indent, 22}, item.name,
                    item.origin.empty() ? Palette::text : Palette::heading);
            if (ui.click(row)) {
                if (branch && ui.hover(arrow)) {
                    if (!folded_.erase(item.id))
                        folded_.insert(item.id);
                    refresh_ = true;
                    continue;
                }
                std::vector<int> order;
                if (ui.gestures.shift) {
                    order.reserve(rows_.size());
                    for (const auto& visibleRow : rows_)
                        order.push_back(visibleRow.index);
                }
                // Keep the destination visible until a click or a hierarchy drop is confirmed.
                if (references && !readOnly && mouse.down && !ui.gestures.control &&
                    !ui.gestures.shift && !ui.gestures.twice && movingSelection.size() == 1 && doc.edit.object())
                    deferredOwner_ = doc.edit.object()->id;
                else select(i, ui.gestures.control, ui.gestures.shift, order);
                if (deferredOwner_ || (edit && !readOnly && i != rootIndex &&
                    (rootIndex < 0 || !doc.edit.selected(rootIndex)) && doc.edit.selected(i))) {
                    drag_ = i;
                    grabX_ = mouse.x;
                    grabY_ = mouse.y;
                }
            }
            if (moving_ && hovered) {
                bool valid = !roots.empty();
                for (int rootIndex : roots)
                    valid &= links_.accepts(rootIndex, i);
                ui.outline(row, valid ? Palette::handle : Palette::error);
            }
        }
        if (button || menu) {
            cancel();
            if (menu) select(clicked, false, false, {});
            const auto point = ui.absolute(button ? Box{std::max(0, width - 212), 66, 0, 0}
                                                  : Box{int(mouse.x), int(mouse.y), 0, 0});
            context(point.x, point.y);
        }
        int reference{};
        if (moving_) {
            if (deferredOwner_ && target == -2) reference = scene.objects[drag_].id;
            bool valid = target >= -1 && !roots.empty() &&
                         std::ranges::all_of(roots, [&](int rootIndex) { return links_.accepts(rootIndex, target); });
            ui.text({10, bottom - 28, width - 14, 24},
                    valid ? (target < 0 ? "Move to root" : "Parent: " + scene.objects[target].name)
                          : reference ? "Drop on object reference" : "Cannot drop here",
                    valid || reference ? Palette::heading : Palette::error);
            if (mouse.released && target >= -1) {
                if (deferredOwner_ && valid) select(drag_, false, false, {});
                if (valid && target >= 0)
                    folded_.erase(scene.objects[target].id);
                if (valid)
                    attach(roots, target);
            }
        } else {
            if (deferredOwner_ && mouse.released) select(drag_, false, false, {});
            const bool hint = edit && width >= 195;
            ui.text({10, bottom - 25, width - (hint ? 100 : 15), 23},
                    std::to_string(count - int(hiddenId >= 0)) + " objects", Palette::muted);
            if (hint) ui.text({width - 85, bottom - 25, 80, 23}, "RMB menu", Palette::muted);
        }
        if (mouse.released || (!mouse.down && !mouse.pressed))
            cancel();
        return reference;
    }
};
}
