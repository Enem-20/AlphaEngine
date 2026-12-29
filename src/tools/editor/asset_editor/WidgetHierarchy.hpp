#pragma once
#include "WidgetSource.hpp"

namespace Editor {
class WidgetHierarchy {
    int scroll_{}, kind_{}, row_{-1};

    bool choosing_{};
    int typeScroll_{};
    static auto types(const WidgetSource& model) {
        static constexpr std::string_view layouts[]{"Label", "Panel", "Button", "Group", "Separator", "Row", "Grid", "Flow"};
        return model.named() ? std::span<const std::string_view>(layouts)
                             : std::span<const std::string_view>(WidgetFields::controls());
    }
  public:
    bool dragging() const { return row_ >= 0 || choosing_; }
    std::string_view type(const WidgetSource& model) const {
        const auto list = types(model);
        return list[kind_ < int(list.size()) ? kind_ : 0];
    }
    void add(const WidgetSource& model, int current, bool child, auto commit) const {
        const int parent = child ? current : model.named() ? -1 : 0;
        commit(model.add(parent, std::string(type(model))), model.named() ? model.size() : parent + 1);
    }
    void reveal(int row, int bottom) {
        const int rows = std::max(1, (bottom - 130) / 25);
        scroll_ = std::clamp(scroll_, std::max(0, row - rows + 1), row);
    }
    void cancel() { row_ = -1; choosing_ = false; }
    void draw(Surface& ui, int width, int bottom, const auto& items, const WidgetSource& model,
              bool testing, bool editable, unsigned selected, auto index, auto find, auto select, auto commit, auto context) {
        ui.text({10, 40, width - 20, 27}, "UI hierarchy", Palette::heading);
        int rows = std::max(1, (bottom - 130) / 25);
        if (!testing && editable && model.valid(0)) {
            const auto list = types(model);
            if (kind_ >= int(list.size())) kind_ = 0;
            if (ui.button({5, bottom - 55, width / 2 - 6, 23}, std::string(list[kind_]) + " v", choosing_))
                choosing_ = !choosing_;
            if (choosing_) {
                typeScroll_ = std::clamp(typeScroll_ + ui.scroll({0, 70, width, bottom - 125}), 0,
                                         std::max(0, int(list.size()) - rows));
                for (int i = typeScroll_; i < std::min(int(list.size()), typeScroll_ + rows); ++i)
                    if (ui.button({5, 70 + (i - typeScroll_) * 25, width - 10, 23}, list[i], i == kind_)) {
                        kind_ = i;
                        choosing_ = false;
                    }
                return;
            }
            const int current = index(selected);
            if (ui.button({width / 2, bottom - 55, width / 2 - 4, 23}, "+ Child", false, current >= 0))
                return add(model, current, true, commit);
            if (ui.button({5, bottom - 29, width / 2 - 6, 23}, "+ Root"))
                return add(model, current, false, commit);
            if (ui.button({width / 2, bottom - 29, width / 2 - 4, 23}, "Delete tree", false, model.canRemove(current)))
                return commit(model.remove(current));
        }
        scroll_ = std::clamp(scroll_ + ui.scroll({0, 70, width, bottom - 70}), 0,
                             std::max(0, int(items.size()) - rows));
        const bool menu = !testing && !dragging() && (ui.gestures.pressed & RightButton) &&
                          ui.hover({0, 70, width, bottom - 125});
        unsigned target{};
        for (int i = scroll_; i < std::min(int(items.size()), scroll_ + rows); ++i) {
            auto& item = items[i];
            int x = 6;
            for (auto* p = find(item.parent); p && x < width / 3; p = find(p->parent))
                x += 12;
            auto title = item.text.empty() ? item.components : item.text;
            Box box{x, 70 + (i - scroll_) * 25, width - x - 5, 23};
            if (menu && ui.hover({0, box.y, width, box.h})) target = item.id;
            if (ui.button(box, title, selected == item.id)) {
                if (!testing && editable) row_ = index(item.id);
                select(item.id);
            }
            if (row_ >= 0 && ui.hover(box) && row_ != index(item.id)) {
                bool before = !model.named() && ui.mouse.y < box.y + 8;
                ui.outline({box.x, box.y, box.w, before ? 3 : box.h}, Palette::handle);
                if (ui.mouse.released) {
                    commit(model.move(std::exchange(row_, -1), index(item.id), before, item.text));
                    return;
                }
            }
        }
        if (menu) context(target);
        if (!ui.mouse.down || ui.mouse.released) row_ = -1;
    }
};
}
