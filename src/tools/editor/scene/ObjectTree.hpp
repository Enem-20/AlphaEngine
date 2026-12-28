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
    std::uint64_t revision_{};
    float grabX_{}, grabY_{};
    bool moving_{}, refresh_{true};
    std::uint64_t nextScroll_{};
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
        moving_ = false;
    }
    void reset() {
        cancel();
        refresh_ = true;
        page_ = -1;
    }
    void draw(Surface& ui, int width, int bottom, Document& doc, bool edit, auto&& select, auto&& create,
              auto&& attach, int rootIndex = -1, int hiddenId = -1) {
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
        if (changed || !edit)
            cancel();
        if (changed) {
            if (!links_.resolve(scene.objects))
                return;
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
        const int n = std::max(1, (bottom - 147) / 22);
        if (reveal && selected_ >= 0) {
            auto found = std::ranges::find(rows_, selected_, &Row::index);
            if (found != rows_.end()) {
                int pos = int(found - rows_.begin());
                scroll_ = std::clamp(scroll_, pos - n + 1, pos);
            }
        }
        ui.fill({0, 40, width, bottom - 40}, Palette::panel);
        ui.text({10, 40, width - 124, 26}, "Hierarchy");
        bool child = ui.button({width - 112, 42, 55, 22}, "+ Child", false, edit && doc.edit.object());
        if (child || ui.button({width - 56, 42, 51, 22}, "+ New", false, edit)) {
            create(child);
            return;
        }
        Box root{0, 70, width, 25};
        const auto& mouse = ui.mouse;
        scroll_ += ui.scroll({0, 40, width, bottom - 40});
        if (drag_ >= 0 && (mouse.down || mouse.released) &&
            (std::abs(mouse.x - grabX_) > 4 || std::abs(mouse.y - grabY_) > 4))
            moving_ = true;
        if (moving_ && ui.hover({0, 96, width, bottom - 96}) && ticks() >= nextScroll_) {
            if (mouse.y < 108)
                --scroll_;
            else if (mouse.y > bottom - 49)
                ++scroll_;
            nextScroll_ = ticks() + 120;
        }
        scroll_ = std::clamp(scroll_, 0, std::max(0, int(rows_.size()) - n));
        int target = -2;
        if (moving_ && (ui.hover(root) || ui.hover({0, 96, width, bottom - 145})))
            target = -1;
        ui.fill(root, moving_ && ui.hover(root) ? Palette::accent : Palette::surface);
        ui.text({11, 70, width - 18, 25}, moving_ ? "Move to root" : scene.name, Palette::text);
        if (ui.click(root))
            select(-1, false, false, {});
        const auto movingSelection = doc.edit.selection();
        const auto roots = moving_ ? links_.roots(movingSelection) : std::vector<int>{};
        for (int k = scroll_; k < std::min(int(rows_.size()), scroll_ + n); ++k) {
            auto [i, depth, branch] = rows_[k];
            auto& item = scene.objects[i];
            int indent = std::min(depth * 16, std::max(0, width - 100));
            Box row{0, 96 + (k - scroll_) * 22, width, 22};
            bool hovered = ui.hover(row);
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
            ui.text({indent + 41, row.y, width - 45 - indent, 22}, item.name,
                    item.origin.empty() ? Palette::text : Palette::heading);
            if (ui.click(row)) {
                if (branch && ui.hover(arrow)) {
                    if (!folded_.erase(item.id))
                        folded_.insert(item.id);
                    refresh_ = true;
                    continue;
                }
                std::vector<int> order;
                order.reserve(rows_.size());
                for (const auto& visibleRow : rows_)
                    order.push_back(visibleRow.index);
                select(i, ui.gestures.control, ui.gestures.shift, order);
                if (edit && i != rootIndex && (rootIndex < 0 || !doc.edit.selected(rootIndex)) && doc.edit.selected(i)) {
                    drag_ = i;
                    grabX_ = mouse.x;
                    grabY_ = mouse.y;
                }
            }
            if (moving_ && hovered) {
                bool valid = true;
                for (int rootIndex : roots)
                    valid &= links_.accepts(rootIndex, i);
                ui.outline(row, valid ? Palette::handle : Palette::error);
            }
        }
        if (moving_) {
            bool valid = target >= -1 && !roots.empty() &&
                         std::ranges::all_of(roots, [&](int rootIndex) { return links_.accepts(rootIndex, target); });
            ui.text({10, bottom - 28, width - 14, 24},
                    valid ? (target < 0 ? "Move to root" : "Parent: " + scene.objects[target].name)
                          : "Cannot drop here",
                    valid ? Palette::heading : Palette::error);
            if (mouse.released && target >= -1) {
                if (valid && target >= 0)
                    folded_.erase(scene.objects[target].id);
                if (valid)
                    attach(roots, target);
            }
        } else {
            if (int(rows_.size()) > n) {
                if (ui.button({6, bottom - 49, 65, 22}, "Up"))
                    scroll_ -= n;
                if (ui.button({74, bottom - 49, 65, 22}, "Down"))
                    scroll_ += n;
            }
            if (width >= 210)
                ui.text({10, bottom - 25, width - 128, 23}, std::to_string(count - int(hiddenId >= 0)) + " objects", Palette::muted);
            if (ui.button({width - 122, bottom - 25, 58, 22}, "+ 2D", false, edit)) create(false, false);
            if (ui.button({width - 61, bottom - 25, 56, 22}, "+ 3D", false, edit)) create(false, true);
        }
        if (mouse.released || (!mouse.down && !mouse.pressed))
            cancel();
    }
};
}
