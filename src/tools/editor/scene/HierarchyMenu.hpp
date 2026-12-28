#pragma once
#include "ContextMenu.hpp"
#include "SceneEdits.hpp"

namespace Editor {
class HierarchyMenu {
  public:
    enum class Action {
        None, New, Empty2D, Empty3D, Child, Focus, Rename, Duplicate, Detach, Delete,
        CreateOrigin, ViewOrigin, ApplyOrigin, RevertOrigin, UnpackOrigin
    };

  private:
    ContextMenu<Action> menu_;
    std::vector<ContextMenu<Action>::Item> items_;
    const Document* document_{};
    std::uint64_t revision_{};
    int page_{}, index_{};

  public:
    bool active() const { return menu_.active(); }
    void close() { menu_.close(); }
    static Action shortcut(auto pressed, bool control, bool shift) {
        if (!control && pressed(Key::Insert)) return shift ? Action::Child : Action::New;
        if (control && !shift) {
            if (pressed(Key::Digit2)) return Action::Empty2D;
            if (pressed(Key::Digit3)) return Action::Empty3D;
            if (pressed(Key::U)) return Action::Detach;
        }
        return {};
    }
    void open(int x, int y, const SceneEdits& edits) {
        auto& doc = edits.document_;
        auto& edit = doc.edit;
        document_ = &doc;
        revision_ = doc.revision();
        page_ = edit.page;
        index_ = edit.index;
        menu_.open(x, y);
        items_ = {{"New object", "Ins", Action::New},
                  {"Empty 2D", "Ctrl+2", Action::Empty2D},
                  {"Empty 3D", "Ctrl+3", Action::Empty3D}};
        auto* object = edit.object();
        if (!object) return;
        const auto selected = edit.selection();
        const bool single = selected.size() == 1;
        const bool movable = !edits.protectedSelection();
        const bool scene = edits.rootIndex < 0;
        const int root = scene ? 0 : edit.scene().objects[edits.rootIndex].id;
        const bool nested = std::ranges::any_of(selected, [&](int index) {
            return edit.scene().objects[index].parent != root;
        });
        items_.push_back({"New child", "Shift+Ins", Action::Child});
        items_.push_back({"Focus", "F", Action::Focus});
        items_.push_back({"Rename", "F2", Action::Rename, single});
        items_.push_back({"Duplicate", "Ctrl+D", Action::Duplicate, movable});
        items_.push_back({"Move to root", "Ctrl+U", Action::Detach, movable && nested});
        if (single && !object->origin.empty()) {
            items_.push_back({"View Origin", {}, Action::ViewOrigin});
            if (scene) {
                items_.push_back({"Apply all", {}, Action::ApplyOrigin});
                items_.push_back({"Revert Origin", {}, Action::RevertOrigin});
                items_.push_back({"Unpack Origin", {}, Action::UnpackOrigin});
            }
        } else if (single && scene) {
            items_.push_back({"Create Origin", {}, Action::CreateOrigin});
        }
        items_.push_back({"Delete", "Del", Action::Delete, movable && edit.scene().canErase(selected)});
    }
    Action draw(Surface& ui, Document& doc, const Window* window) {
        if (document_ != &doc || revision_ != doc.revision() || page_ != doc.edit.page || index_ != doc.edit.index ||
            (ui.gestures.pressed & Editor::RightButton)) {
            close();
            return {};
        }
        if (window) {
            if (window->isKeyPressed(Key::Escape)) return menu_.key(MenuKey::Cancel, items_);
            if (window->isKeyPressed(Key::Up)) menu_.key(MenuKey::Up, items_);
            if (window->isKeyPressed(Key::Down)) menu_.key(MenuKey::Down, items_);
            if (window->isKeyPressed(Key::Enter) || window->isKeyPressed(Key::NumpadEnter))
                return menu_.key(MenuKey::Accept, items_);
        }
        return menu_.draw(ui, {0, 0, ui.width, ui.height}, items_);
    }
};
}
