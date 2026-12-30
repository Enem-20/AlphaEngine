#pragma once
#include "ContextMenu.hpp"
#include "SceneEdits.hpp"
#include "vcs/RevisionMenu.hpp"

namespace Editor {
class HierarchyMenu {
  public:
    enum class Action {
        None, New, Empty2D, Empty3D, Child, Focus, Rename, Duplicate, Detach, Delete,
        CreateOrigin, ViewOrigin, ApplyOrigin, RevertOrigin, UnpackOrigin, AddComponent,
        ResetView, ToggleGrid, ToggleSnap, NewScene2D, NewScene3D, RenameScene, DeleteScene,
        ViewUI, IsolateUI, OpenSource
    };
    struct Point { int x, y; };

  private:
    using Command = Vcs::ContextCommand<Action>;
    ContextMenu<Command> menu_;
    std::vector<ContextMenu<Command>::Item> items_;
    const Document* document_{};
    std::uint64_t revision_{};
    int page_{}, index_{};
    std::vector<int> selection_;
    std::optional<Point> placement_;

    void begin(int x, int y, Document& doc) {
        document_ = &doc;
        revision_ = doc.revision();
        page_ = doc.edit.page;
        index_ = doc.edit.index;
        selection_ = doc.edit.selection();
        placement_.reset();
        menu_.open(x, y);
    }

  public:
    bool active() const { return menu_.active(); }
    auto placement() const { return placement_; }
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
    void openScenes(int x, int y, Document& doc, bool row) {
        begin(x, y, doc);
        items_ = {{"New 2D scene", {}, Action::NewScene2D}, {"New 3D scene", {}, Action::NewScene3D}};
        if (row) {
            items_.push_back({"New object", "Ins", Action::New});
            items_.push_back({"Rename scene", {}, Action::RenameScene});
            items_.push_back({"Delete scene", {}, Action::DeleteScene, doc.edit.data.scenes.size() > 1});
        }
    }
    void openWidget(int x, int y, Document& doc) {
        begin(x, y, doc);
        items_ = {{"Isolate widget", {}, Action::IsolateUI}, {"View UI", {}, Action::ViewUI},
                  {"Open source", {}, Action::OpenSource}};
    }
    void openView(int x, int y, const SceneEdits& edits, bool grid, bool snap) {
        if (edits.document_.edit.object()) return open(x, y, edits);
        begin(x, y, edits.document_);
        placement_ = Point{x, y};
        const bool spatial = edits.document_.edit.scene().spatial();
        items_ = {{"New object here", {}, Action::New},
                  {"Empty 2D here", {}, Action::Empty2D},
                  {"Empty 3D here", {}, Action::Empty3D},
                  {spatial ? "Reset camera" : "Fit canvas", "Home", Action::ResetView}};
        if (!spatial) items_.push_back({grid ? "Hide grid" : "Show grid", {}, Action::ToggleGrid});
        items_.push_back({snap ? "Disable snap" : "Enable snap", "S", Action::ToggleSnap});
    }
    void open(int x, int y, const SceneEdits& edits) {
        auto& edit = edits.document_.edit;
        begin(x, y, edits.document_);
        items_ = {{"New object", "Ins", Action::New},
                  {"Empty 2D", "Ctrl+2", Action::Empty2D},
                  {"Empty 3D", "Ctrl+3", Action::Empty3D}};
        auto* object = edit.object();
        if (!object) return;
        const auto& selected = selection_;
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
        if (single) items_.push_back({"Add component", {}, Action::AddComponent});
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
    static bool writes(Action action) {
        switch (action) {
        case Action::Focus: case Action::ResetView: case Action::ToggleGrid: case Action::ToggleSnap:
        case Action::ViewOrigin: case Action::ViewUI: case Action::IsolateUI: case Action::OpenSource:
        case Action::None: return false;
        default: return true;
        }
    }
    Command draw(Surface& ui, Document& doc, const Window* window, bool readOnly = false, bool versions = false,
                 bool draft = false) {
        if (document_ != &doc || revision_ != doc.revision() || page_ != doc.edit.page || index_ != doc.edit.index ||
            selection_ != doc.edit.selection() || (ui.gestures.pressed & Editor::RightButton)) {
            close();
            return {};
        }
        if (readOnly)
            for (auto& item : items_)
                if (writes(item.action.local)) item.enabled = false;
        if (!versions) return menu_.draw(ui, window, items_);
        const Vcs::RevisionMenu::Options options{.draft = draft};
        const auto commands = Vcs::RevisionMenu::commands<Command>(options);
        items_.push_back({"Version Control", {}, {}, true, options.visible(commands), 270});
        auto choice = menu_.draw(ui, window, items_);
        items_.pop_back();
        return choice;
    }
};
}
