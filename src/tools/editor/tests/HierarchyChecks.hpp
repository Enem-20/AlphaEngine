#pragma once
#include "ObjectTree.hpp"
#include "HierarchyMenu.hpp"

namespace Editor {
inline Status checkHierarchyTree(Surface& ui) {
    using Action = HierarchyMenu::Action;
    auto shortcut = [](Key expected, bool ctrl = false, bool shift = false) {
        return HierarchyMenu::shortcut([&](Key k) { return expected == k; }, ctrl, shift);
    };
    if (shortcut(Key::Insert) != Action::New || shortcut(Key::Insert, false, true) != Action::Child ||
        shortcut(Key::Digit2, true) != Action::Empty2D || shortcut(Key::Digit3, true) != Action::Empty3D ||
        shortcut(Key::U, true) != Action::Detach || shortcut(Key::Digit3) != Action::None)
        return fail("Hierarchy shortcuts");
    Document doc({});
    SceneEdits edits{doc};
    auto& edit = doc.edit;
    for (int i = 0; i < 6; ++i) edits.addObject(false);
    ObjectTree tree;
    HierarchyMenu menu;
    auto pointer = [&](int x, int y) {
        ui.begin(nullptr);
        ui.mouse.x = float(x);
        ui.mouse.y = float(y);
        ui.mouse.inside = true;
    };
    auto draw = [&](bool enabled = true, int height = 400) {
        tree.draw(ui, 240, height, doc, enabled,
            [&](int i, bool control, bool shift, const std::vector<int>& order) {
                auto change = edit.pick(i, control, shift, order);
                edit.select(std::move(change.indices), change.active, change.anchor);
            },
            [&](int x, int y) { menu.open(x, y, edits); },
            [&](const std::vector<int>& indices, int parent) { (void)edits.reparent(indices, parent); },
            edits.rootIndex, edits.hiddenId);
    };
    auto context = [&](int y, bool enabled = true) {
        pointer(66, y);
        ui.gestures.pressed = Editor::RightButton;
        draw(enabled);
    };
    auto choose = [&](int y) {
        pointer(90, y);
        ui.mouse.pressed = true;
        return menu.draw(ui, doc, nullptr).local;
    };
    context(106, false);
    if (menu.active()) return fail("Hierarchy commands available during Play");
    context(128);
    if (!menu.active() || edit.index != 1 || choose(128 + 3 * 22 + 10) != Action::Child)
        return fail("Hierarchy context did not target the clicked object");
    context(249);
    if (edit.object() || choose(249 + 2 * 22 + 10) != Action::Empty3D)
        return fail("Hierarchy background menu did not offer a 3D entity");
    context(106);
    doc.store("Rename");
    edit.object()->name = "Renamed";
    if (choose(116) != Action::None || menu.active()) return fail("Stale hierarchy command");
    doc.undo();
    edit.select({1, 2}, 1);
    context(150);
    if (edit.selection().size() != 2 || choose(150 + 6 * 22 + 10) != Action::Duplicate)
        return fail("Opening a hierarchy menu broke group selection");
    menu.openView(80, 120, edits, true, false);
    edit.select({2}, 2);
    if (choose(120 + 6 * 22 + 10) != Action::None || menu.active())
        return fail("Scene menu acted on a stale group");
    edit.select({1, 2}, 1);
    menu.openScenes(80, 120, doc, true);
    if (choose(120 + 4 * 22 + 10) != Action::None) return fail("Scene menu removed the only scene");
    menu.openScenes(80, 120, doc, false);
    if (choose(120 + 22 + 10) != Action::NewScene3D) return fail("Missing scene creation menu");
    auto drag = [&](int from, int to) {
        pointer(68, from);
        ui.mouse.pressed = ui.mouse.down = true;
        draw();
        pointer(68, to);
        ui.mouse.released = true;
        draw();
    };
    const auto before = doc.history().head();
    auto attached = [&](int parent) {
        return edit.scene().objects[1].parent == parent && edit.scene().objects[2].parent == parent;
    };
    const int rootId = edit.scene().objects[0].id;
    drag(128, 106);
    if (!attached(rootId)) return fail("Hierarchy group drag");
    doc.undo();
    if (doc.history().head() != before || !attached(0) || edit.selection().size() != 2)
        return fail("One Undo did not restore the detached group");
    doc.undo(true);
    if (!attached(rootId)) return fail("Hierarchy drag redo");
    const auto moved = doc.history().head();
    drag(106, 128);
    if (doc.history().head() != moved) return fail("Dropped a parent on its child");
    edit.select({1, 2}, 1);
    drag(150, 80);
    if (!attached(0)) return fail("Dropping a group on the scene root");
    doc.undo();
    if (!attached(rootId)) return fail("Undo dropping at root");
    edits.rootIndex = 0;
    context(106);
    if (choose(106 + 6 * 22 + 10) != Action::None) return fail("Origin root duplication in context menu");
    menu.openView(80, 106, edits, true, false);
    if (choose(106 + 9 * 22 + 10) != Action::None) return fail("Deleted Origin root in viewport menu");
    const auto protectedHead = doc.history().head();
    drag(106, 172);
    if (doc.history().head() != protectedHead) return fail("Origin root drag");
    pointer(80, 102);
    draw(true, 168);
    if (tree.navigate(edit, Key::PageDown) != 2) return fail("Hierarchy page navigation");
    pointer(235, 137);
    ui.mouse.pressed = ui.mouse.down = true;
    draw(true, 168);
    pointer(235, 137);
    ui.mouse.released = true;
    draw(true, 168);
    pointer(68, 127);
    ui.mouse.pressed = true;
    draw(true, 168);
    if (edit.index != 5 || tree.navigate(edit, Key::PageUp) != 3)
        return fail("Hierarchy scrollbar or page up");
    {
        Document level({});
        SceneEdits placement{level};
        auto& state = level.edit;
        auto& initial = state.scene();
        initial.append({"Base", "Rectangle", 60, 40, 8, 8, "#ffffff"});
        initial.append({"Child", "Rectangle", 62, 44, 8, 8, "#ffffff"}, 0);
        initial.append({"Other", "Rectangle", 80, 80, 8, 8, "#ffffff"});
        state.select({0, 1, 2}, 0);
        Object point = *state.object();
        point.x = 125;
        point.y = 94;
        auto copy = placement.duplicate(&point);
        if (!copy || state.scene().objects.size() != 6 || state.selection().size() != 2)
            return fail("Duplicate at cursor repeated a child or lost the selected group");
        const auto& items = state.scene().objects;
        if (items[3].x != 125 || items[4].parent != items[3].id || items[4].y != 98 || items[5].x != 145)
            return fail("Duplicate at cursor changed offsets or parent links");
        level.undo();
        if (state.scene().objects.size() != 3 || state.selection().size() != 3)
            return fail("Undo did not restore source group");
        point.x = 320;
        const auto previous = level.history().head();
        if (placement.duplicate(&point) || level.history().head() != previous || state.scene().objects.size() != 3)
            return fail("Off-canvas duplicate partially changed scene");
    }
    ui.begin(nullptr);
    return ui.finish();
}
}
