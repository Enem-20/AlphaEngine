#pragma once
#include "Marquee.hpp"
#include "Project.hpp"

namespace Editor {
inline Status checkSelection(const Surface& ui) {
    Selection edit;
    auto& objects = edit.scene().objects;
    objects.resize(1024);
    for (int i = 0; i < int(objects.size()); ++i) objects[i].id = i + 1;
    objects[2].parent = objects[3].id;
    objects[3].parent = objects[4].id;
    Links links;
    if (!links.resolve(objects) || links.roots({2,1,4,3,1}) != std::vector<int>{1,4})
        return fail("Nested selection did not preserve root order");
    const auto owners = links.branchOwners({2,4});
    if (owners[1] != -1 || owners[2] != 4 || owners[3] != 4 || owners[4] != 4)
        return fail("Nested selection assigned duplicate owners");
    edit.select({2,4,-1,4,8,1,9,10,1024}, -1);
    std::swap(objects[4], objects[10]);
    if (edit.selection() != std::vector<int>{2,10,8,1,9,4} || edit.anchorId != 11)
        return fail("Reordered selection lost object IDs");
    edit.select({2,4}, 2, 2);
    auto pick = [&](int i, bool ctrl, bool shift) {
        auto change = edit.pick(i, ctrl, shift, {4,3,2,1,0});
        edit.select(std::move(change.indices), change.active, change.anchor);
    };
    pick(1, true, true);
    if (edit.selection() != std::vector<int>{2,1,4} || edit.index != 1)
        return fail("Additive range selection changed order");
    pick(1, true, false);
    if (edit.selection() != std::vector<int>{2,4} || edit.index != 4)
        return fail("Selection toggle did not preserve the last active object");
    Marquee marquee;
    auto mouse = ui.mouse;
    mouse = {};
    mouse.hasEdgePositions = true;
    mouse.pressX = mouse.pressY = 10;
    mouse.x = mouse.y = 150;
    mouse.down = true;
    marquee.begin(mouse, 1, {2});
    Box area{0,0,100,100};
    auto collect = [](float, float, float right, float, auto add) {
        add(2);
        if (right >= 90) add(3);
        add(1);
    };
    std::vector<int> group;
    auto commit = [&](std::vector<int> indices, int active, int anchor) {
        if (active == 1 && anchor == 1) group = std::move(indices);
    };
    auto box = marquee.update(mouse, false, area, 4, collect, commit);
    std::vector<int> preview{1};
    marquee.mergeInto(preview);
    if (!box || box->w != 90 || preview != std::vector<int>{1,2,3} || !group.empty())
        return fail("Unexpected drag selection preview");
    mouse.down = false;
    mouse.released = true;
    mouse.releaseX = mouse.releaseY = 70;
    marquee.update(mouse, false, area, 4, collect, commit);
    if (marquee.active() || group != std::vector<int>{2,1})
        return fail("Selection did not use mouse release coordinates");
    group.clear();
    marquee.begin(mouse, 1, {});
    marquee.update(mouse, true, area, 4, collect, commit);
    if (marquee.active() || !group.empty()) return fail("Navigation did not cancel selection");
    return {};
}
}
