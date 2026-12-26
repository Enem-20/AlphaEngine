#pragma once
#include "WidgetSource.hpp"

namespace Editor {
class WidgetHierarchy {
    int scroll_{}, kind_{}, row_{-1};

  public:
    bool dragging() const { return row_ >= 0; }
    void cancel() { row_ = -1; }
    void draw(Surface& ui, int width, int bottom, const auto& items, const WidgetSource& model,
              bool testing, bool editable, unsigned selected, auto index, auto find, auto select, auto commit) {
        ui.text({10, 40, width - 20, 27}, "UI hierarchy", 0x93c5f5);
        int rows = std::max(1, (bottom - 130) / 25);
        if (!testing && editable && model.valid(0)) {
            const auto& types = WidgetFields::controls();
            if (ui.button({5, bottom - 55, width / 2 - 6, 23}, types[kind_]))
                kind_ = (kind_ + 1) % types.size();
            if (ui.button({width / 2, bottom - 55, width / 2 - 4, 23}, "+ Child"))
                return commit(model.add(selected ? index(selected) : 0, std::string(types[kind_])));
            if (ui.button({5, bottom - 29, width - 10, 23}, "Delete subtree", false, index(selected) > 0))
                return commit(model.remove(index(selected)));
        }
        scroll_ = std::clamp(scroll_ + ui.scroll({0, 70, width, bottom - 70}), 0,
                             std::max(0, int(items.size()) - rows));
        for (int i = scroll_; i < std::min(int(items.size()), scroll_ + rows); ++i) {
            auto& item = items[i];
            int x = 6;
            for (auto* p = find(item.parent); p && x < width / 3; p = find(p->parent))
                x += 12;
            auto title = item.text.empty() ? item.components : item.text;
            Box box{x, 70 + (i - scroll_) * 25, width - x - 5, 23};
            if (ui.button(box, title, selected == item.id)) {
                if (!testing) row_ = index(item.id);
                select(item.id);
            }
            if (row_ >= 0 && ui.hover(box) && row_ != index(item.id)) {
                bool before = !model.named() && ui.mouse.y < box.y + 8;
                ui.outline({box.x, box.y, box.w, before ? 3 : box.h}, 0x56ddff);
                if (ui.mouse.released) {
                    commit(model.move(std::exchange(row_, -1), index(item.id), before, item.text));
                    return;
                }
            }
        }
        if (!ui.mouse.down || ui.mouse.released) row_ = -1;
    }
};
}
