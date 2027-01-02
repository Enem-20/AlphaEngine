#pragma once

#include "OriginSession.hpp"
#include "OriginChanges.hpp"
#include "OriginInspector.hpp"

namespace Editor {
inline Status checkOverridePanel(Surface& ui, const std::filesystem::path& dir) {
    Document doc(dir / "scenes.json");
    doc.edit.scene().append({"Item", "Rectangle", 12, 13, 8, 8, "#ffffff"});
    doc.edit.select({0}, 0);
    if (auto s = Origin::create(doc); !s) return s;
    doc.edit.object()->color = "#123456";
    OriginInspector panel;
    auto click = [&](int x, int y, bool enabled = true) {
        ui.begin(nullptr);
        ui.mouse = {.x=float(x), .y=float(y), .pressed=true, .inside=true};
        return panel.draw(ui, doc, 20, 300, enabled);
    };
    panel.open(doc);
    if (!click(280, 222) || doc.edit.object()->color != "#ffffff")
        return fail("Inspector override button did not restore the value");
    doc.undo();
    if (doc.edit.object()->color != "#123456" || !click(280, 222) || doc.edit.object()->color != "#ffffff")
        return fail("Inspector override list did not refresh after undo");
    doc.undo();
    if (click(280, 222, false) || doc.edit.object()->color != "#123456")
        return fail("Play allowed overriding a scene value");
    doc.edit.object()->width = 15;
    panel.open(doc);
    if (!click(225, 270) || doc.edit.object()->color != "#ffffff" || doc.edit.object()->width != 8)
        return fail("Inspector component reset left a renderer override");
    doc.undo();
    if (doc.edit.object()->color != "#123456" || doc.edit.object()->width != 15)
        return fail("Inspector component reset was split across multiple undo steps");
    doc.edit.object()->width = 8;
    const auto name = doc.edit.object()->origin;
    if (auto ok = Origin::insert(doc, name); !ok) return ok;
    if (auto ok = Origin::insert(doc, name); !ok) return ok;
    doc.edit.object()->color = "#010203";
    doc.edit.select({0}, 0);
    doc.edit.object()->x = 67;
    panel.open(doc);
    if (!click(215, 222)) return fail("Apply override button missing");
    auto published = [&] {
        const auto& items = doc.edit.scene().objects;
        auto changes = OriginChanges::inspect(doc);
        auto source = OriginLibrary(doc).load(name);
        return source && source->objects.front().color == "#123456" && changes && changes->entries().empty() &&
               items[0].x == 67 && items[0].color == "#123456" && items[1].color == "#123456" &&
               items[2].color == "#010203";
    };
    if (!published()) return fail("Apply lost an instance override, kept a pin or changed placement");
    doc.undo();
    if (!doc.edit.origins.empty() || doc.edit.scene().objects[1].color != "#ffffff")
        return fail("Undo did not restore all Origin instances");
    doc.undo(true);
    if (!published()) return fail("Redo did not restore applied override");
    doc.undo();
    panel.open(doc);
    if (!click(30, 164) || click(280, 222)) return fail("Back left origin overrides open");
    panel.open(doc);
    doc.edit.scene().append({"Another", "Rectangle", 34, 23, 10, 10, "#aaaaaa"});
    doc.edit.select({1}, 1);
    if (click(280, 222)) return fail("Inspector kept overrides from a different object");
    ui.begin(nullptr);
    return {};
}

inline Status checkOriginOverrides(const std::filesystem::path& dir) {
    Document doc(dir / "scenes.json");
    auto& edit = doc.edit;
    auto& scene = edit.scene();
    scene.append({"Root", "Rectangle", 20, 20, 16, 16, "#fafafa"});
    scene.append({"Tip", "Rectangle", 25, 26, 4, 4, "#eeeeee"}, 0);
    scene.append({"Point", "Rectangle", 29, 28, 1, 1, "#eeeeee"}, 1);
    scene.objects[0].components.push_back({"Stats", {{"value", 2}, {"bonus", 8}}});
    edit.select({0}, 0);
    if (auto s = Origin::create(doc); !s) return s;
    const auto name = edit.object()->origin;
    auto& root = *edit.object();
    root.name = "Custom";
    root.components.front().fields.front().value = 7;
    root.components.push_back({"Local", {{"flag", 1}}});
    root.originOverrides = {"color", "field:Stats:bonus"};
    auto original = edit.scene();
    root.x += 10;
    if (auto s = edit.scene().propagate(original); !s) return s;
    auto changes = OriginChanges::inspect(doc);
    if (!changes || changes->entries().size() != 5) return fail("Wrong root override or placement count");
    auto group = std::ranges::find_if(changes->entries(), [](const auto& entry) { return entry.type == "Stats"; });
    if (group == changes->entries().end()) return fail("Missing component override");
    edit.object()->components.front().fields.back().value = 16;
    if (changes->revertComponent(doc, *group) || edit.object()->components.front().fields.back().value != 16)
        return fail("Component reset accepted stale sibling values");
    edit.object()->components.front().fields.back().value = 8;
    if (auto s = changes->revertComponent(doc, *group); !s) return s;
    if (edit.object()->components.front().fields.front().value != 2 ||
        edit.object()->originOverrides != std::vector<std::string>{"color"} || edit.object()->name != "Custom" ||
        edit.object()->components.size() != 2 || edit.object()->x != 30)
        return fail("Reset one component changed a sibling, placement or pinned field");
    doc.undo();
    if (edit.object()->components.front().fields.front().value != 7 || edit.object()->originOverrides.size() != 2)
        return fail("Undo did not restore a pinned field from group reset");
    auto revert = [&](std::string_view title) -> Status {
        auto list = OriginChanges::inspect(doc);
        if (!list) return fail(list.error());
        for (const auto& change : list->entries())
            if (change.title() == title) return list->revert(doc, change);
        return fail("Missing override " + std::string(title));
    };
    if (auto s = revert("Stats.value"); !s) return s;
    auto preserved = [&] {
        return edit.object()->name == "Custom" && edit.object()->x == 30 &&
               edit.object()->components.size() == 2 && edit.object()->originOverrides.size() == 2;
    };
    auto value = [&] { return edit.object()->components.front().fields.front().value; };
    if (!preserved() || value() != 2) return fail("Reverting one field changed other overrides");
    doc.undo();
    if (!preserved() || value() != 7) return fail("Origin field undo lost its previous value");
    doc.undo(true);
    if (!preserved() || value() != 2) return fail("Origin field redo lost its new value");
    if (auto s = revert("Rectangle.color"); !s) return s;
    if (auto s = revert("Stats.bonus"); !s) return s;
    if (!edit.object()->originOverrides.empty()) return fail("Matching overrides remained pinned");
    if (auto s = revert("Local"); !s) return s;
    if (edit.object()->components.size() != 1) return fail("Added component remained attached");
    edit.object()->components.clear();
    edit.object()->originOverrides.push_back("removed:Stats");
    if (auto s = revert("Stats"); !s) return s;
    if (!edit.object()->originOverrides.empty() || edit.object()->components.size() != 1 || value() != 2)
        return fail("Could not restore removed component");
    if (auto s = revert("Name"); !s) return s;
    edit.select({1}, 1);
    auto before = edit.scene();
    edit.object()->x += 5;
    if (auto s = edit.scene().propagate(before); !s) return s;
    auto movement = OriginChanges::inspect(doc);
    if (!movement || movement->entries().size() != 1 || movement->entries()[0].title() != "Transform2D.x")
        return fail("Child placement included parent motion");
    if (auto s = revert("Transform2D.x"); !s) return s;
    if (edit.object()->x != 35 || edit.scene().objects[2].x != 39)
        return fail("Child placement did not follow restored transform");
    auto head = doc.history().head();
    if (movement->revert(doc, movement->entries().front()) || doc.history().head() != head)
        return fail("Stale override changed history");
    auto source = OriginLibrary(doc).load(name);
    if (!source || source->objects[0].name != "Root" || source->objects[1].x != 25 || !edit.origins.empty())
        return fail("Selective revert changed shared Origin");
    edit.select({0}, 0);
    edit.object()->name = "Local";
    edit.object()->components.front().fields.front().value = 19;
    auto update = OriginChanges::inspect(doc);
    if (!update || update->entries().size() != 2) return fail("Missing override to publish");
    if (auto ok = update->apply(doc, update->entries().back()); !ok) return ok;
    source = OriginLibrary(doc).load(name);
    auto remaining = OriginChanges::inspect(doc);
    if (!source || source->objects[0].components.front().fields.front().value != 19 ||
        source->objects[0].name != "Root" || !remaining || remaining->entries().size() != 1 ||
        remaining->entries().front().title() != "Name" || edit.object()->name != "Local" ||
        update->apply(doc, update->entries().front()))
        return fail("Applying a single field published another change or accepted stale input");
    return {};
}

inline Status checkNestedOrigins(const std::filesystem::path& dir) {
    if (auto s = checkOriginOverrides(dir / "overrides"); !s) return s;
    Document doc(dir / "scenes.json");
    auto create = [&](std::string title, bool child) -> Result<std::string> {
        auto& scene = doc.edit.scene();
        int root = scene.append({title, "Rectangle", 20, 20, 16, 16, "#ffffff"});
        if (child) {
            int i = scene.append({"Tip", "Rectangle", 25, 26, 4, 4, "#eeeeee"}, root);
            scene.objects[i].components.push_back({"Stats", {{"value", 2}}});
        }
        doc.edit.select({root}, root);
        if (auto s = Origin::create(doc); !s) return fail(s.error());
        return doc.edit.object()->origin;
    };
    auto leaf = create("Leaf", true);
    if (!leaf) return fail(leaf.error());
    auto stem = create("Stem", false);
    if (!stem) return fail(stem.error());
    OriginSession parent;
    if (auto s = parent.open(doc, *stem); !s) return s;
    if (auto s = parent.insert(*leaf); !s) return s;
    if (!parent.document.edit.object() || parent.document.edit.object()->origin != *leaf ||
        doc.edit.scene().objects.size() != 5 || doc.edit.scene().objects[3].originPath.size() != 1)
        return fail("Nested Origin insertion lost its owner or child identity");
    if (auto s = parent.undo(false); !s) return s;
    if (parent.document.edit.scene().objects.size() != 1 || doc.edit.scene().objects.size() != 3)
        return fail("Undo did not remove a nested Origin");
    if (auto s = parent.undo(true); !s) return s;
    parent.document.store();
    parent.document.edit.scene().objects[2].color = "#112233";
    if (auto s = parent.sync(); !s) return s;
    auto& scene = doc.edit.scene();
    int outer = scene.append({"Tree", "Rectangle", 20, 20, 20, 20, "#ffffff"});
    if (!scene.reparent(2, outer)) return fail("Cannot parent nested Origin");
    doc.edit.select({outer}, outer);
    if (auto s = Origin::create(doc); !s) return s;
    const auto tree = doc.edit.object()->origin;
    doc.edit.data.scenes.push_back({"Second", {}});
    doc.edit.page = 1;
    if (auto s = Origin::insert(doc, tree); !s) return s;
    auto& copy = doc.edit.scene().objects;
    if (copy.size() != 4 || copy[2].origin != *leaf || copy[2].originPath.size() != 2 ||
        copy[3].originPath.size() != 2 || copy[3].color != "#112233")
        return fail("Nested Origin path lost during capture or placement");
    copy[3].material = "materials/local.mat";
    auto head = doc.history().head();
    OriginSession child;
    if (auto s = child.open(doc, *leaf); !s) return s;
    if (child.insert(*leaf) || child.insert(tree) || doc.history().head() != head || child.pending())
        return fail("Cyclic Origin changed the project or session");
    child.document.store();
    auto& tip = child.document.edit.scene().objects[1];
    tip.color = "#112233";
    tip.material = "materials/shared.mat";
    tip.components.front().fields.front().value = 8;
    if (auto s = child.sync(); !s) return s;
    auto current = [&]() -> const Object& { return doc.edit.scene().objects[3]; };
    auto propagated = [&] {
        auto& first = doc.edit.data.scenes[0].objects;
        return first[1].material == "materials/shared.mat" && first[4].material == first[1].material &&
               current().material == "materials/local.mat" && current().components.front().fields.front().value == 8;
    };
    if (!propagated()) return fail("Nested Origin did not propagate through multiple definitions and scenes");
    doc.undo();
    if (doc.history().head() != head || current().components.front().fields.front().value != 2 ||
        current().material != "materials/local.mat") return fail("Nested Origin undo lost local edits");
    doc.undo(true);
    if (!propagated()) return fail("Nested Origin redo did not restore changes");
    if (auto s = doc.save(); !s) return s;
    if (auto s = doc.load(); !s) return s;
    doc.edit.page = 1;
    if (!propagated() || current().originPath.size() != 2) return fail("Nested Origin reload lost links");
    if (auto s = child.open(doc, *leaf); !s) return s;
    child.document.store();
    child.document.edit.scene().objects[1].color = "#445566";
    if (auto s = child.sync(); !s) return s;
    if (doc.edit.data.scenes[0].objects[1].color != "#445566" || current().color != "#112233")
        return fail("Coincident parent override lost after nested Origin reload");
    doc.edit.select({3}, 3);
    doc.edit.object()->color = "#abbaee";
    auto overrides = OriginChanges::inspect(doc);
    if (!overrides || overrides->owner() != tree) return fail("Nested override missed outer definition");
    auto color = std::ranges::find_if(overrides->entries(), [](const auto& entry) {
        return entry.title() == "Rectangle.color";
    });
    if (color == overrides->entries().end()) return fail("Missing nested color override");
    if (auto s = overrides->revert(doc, *color); !s) return s;
    if (current().color != "#112233" || current().material != "materials/local.mat")
        return fail("Nested field reset bypassed parent overrides");
    doc.edit.object()->color = "#ccbbaa";
    doc.edit.object()->name = "Custom Tip";
    auto group = OriginChanges::inspect(doc);
    if (!group) return fail(group.error());
    auto renderer = std::ranges::find_if(group->entries(), [](const auto& entry) { return entry.type == "Rectangle"; });
    if (renderer == group->entries().end()) return fail("Missing nested renderer group");
    if (auto s = group->revertComponent(doc, *renderer); !s) return s;
    if (current().color != "#112233" || current().material != "materials/shared.mat" ||
        current().name != "Custom Tip" || current().originPath.size() != 2)
        return fail("Nested component reset lost a parent override or unrelated value");
    doc.undo();
    if (current().color != "#ccbbaa" || current().material != "materials/local.mat")
        return fail("Undo did not restore all nested component overrides");
    doc.edit.object()->color = "#112233";
    doc.edit.object()->name = "Tip";
    doc.edit.select({2}, 2);
    const auto tipId = current().id;
    auto& nested = doc.edit.scene();
    int extra = nested.append({"Local", "Rectangle", 20, 20, 4, 4, "#ffffff"}, 2);
    std::swap(nested.objects[3], nested.objects[extra]);
    if (auto s = Origin::insert(doc, *leaf, true); !s) return s;
    if (current().id != tipId || current().material != "materials/shared.mat" || current().color != "#112233" ||
        current().originPath.size() != 2) return fail("Nested revert bypassed parent overrides");
    doc.edit.scene().objects[3].width = 9;
    if (auto s = Origin::apply(doc); !s) return s;
    if (doc.edit.data.scenes[0].objects[1].width != 9 || doc.edit.data.scenes[0].objects[1].color != "#445566" ||
        current().width != 9 ||
        current().color != "#112233") return fail("Nested apply lost identity or parent overrides");
    SceneEdits edits{doc};
    auto moved = edits.reparent(2, 0);
    if (!moved || !*moved || current().originPath.size() != 2)
        return fail("Moving within an Origin lost the owning link");
    doc.undo();
    moved = edits.reparent(2, -1);
    if (!moved || !*moved || doc.edit.scene().objects[2].origin != *leaf ||
        !doc.edit.scene().objects[2].originPath.empty() || !current().originPath.empty() ||
        !current().originNode || current().id != tipId)
        return fail("Moving a nested Origin out did not preserve the inner link");
    doc.undo();
    auto clone = doc.edit.scene().duplicate(2);
    if (clone < 0 || !doc.edit.scene().objects[clone].originPath.empty() ||
        doc.edit.scene().objects[clone].origin != *leaf)
        return fail("Duplicated nested Origin retained an outer link");
    doc.edit.select({0}, 0);
    if (auto s = Origin::unpack(doc); !s) return s;
    if (!doc.edit.object()->origin.empty() || doc.edit.scene().objects[1].origin != *stem ||
        !doc.edit.scene().objects[1].originPath.empty() || current().originPath.size() != 1)
        return fail("Unpacking deleted the nested Origin");
    doc.undo();
    if (doc.edit.object()->origin != tree || current().originPath.size() != 2)
        return fail("Undo failed to restore nested instance ownership");
    if (auto s = child.open(doc, *leaf); !s) return s;
    child.document.store();
    child.document.edit.scene().append({"Bud", "Rectangle", 22, 24, 4, 4, "#abcdef"}, 0);
    if (auto s = child.sync(); !s) return s;
    auto count = [&] {
        return std::ranges::count_if(doc.edit.scene().objects, [](const Object& o) { return o.name == "Bud"; });
    };
    if (count() != 2) return fail("Added Origin node missing in nested or independent clone");
    child.document.store();
    auto& branch = child.document.edit.scene().objects;
    std::swap(branch[1], branch[2]);
    if (auto s = child.sync(); !s) return s;
    const int reorderedTip = doc.edit.scene().indexOf(tipId);
    if (current().name != "Bud" || current().originPath.size() != 2 || reorderedTip < 0 ||
        doc.edit.scene().objects[reorderedTip].color != "#112233")
        return fail("Nested Origin reorder lost identity or overrides");
    if (auto s = child.undo(false); !s) return s;
    if (current().id != tipId) return fail("Undo failed to restore nested Origin order");
    const auto bud = std::ranges::find_if(doc.edit.scene().objects, [](const Object& o) {
        return o.name == "Bud" && o.originPath.size() == 2;
    });
    if (bud == doc.edit.scene().objects.end()) return fail("New Origin node lost nested identity");
    bud->color = "#defabc";
    head = doc.history().head();
    child.document.store();
    child.document.edit.scene().erase(2);
    if (child.sync() || !child.pending() || head != doc.history().head() || count() != 2)
        return fail("Deleting overridden nested Origin node changed the project");
    bud->color = "#abcdef";
    if (auto s = child.sync(); !s) return s;
    if (count() != 0) return fail("Deleted Origin node remained in an instance");
    if (auto s = parent.open(doc, *stem); !s) return s;
    parent.document.store();
    auto& stemScene = parent.document.edit.scene();
    stemScene.move(stemScene.branch(1), 4, 6);
    stemScene.append({"Stem only", "Rectangle", 25, 27, 4, 4, "#ffaa00"}, 1);
    if (auto s = parent.sync(); !s) return s;
    doc.edit.select({2}, 2);
    doc.edit.scene().append({"New", "Rectangle", 26, 28, 4, 4, "#00aaff"}, 2);
    if (auto s = Origin::apply(doc); !s) return s;
    auto definition = OriginLibrary(doc).load(*leaf);
    if (!definition || definition->objects.size() != 3 || definition->objects[0].x != 20 ||
        definition->objects[1].x != 25 || definition->objects[2].name != "New" ||
        definition->objects[2].x != 22 || definition->objects[2].y != 22)
        return fail("Nested Apply leaked parent placement or an inherited sibling into the child asset");
    int added = -1;
    for (int i : doc.edit.scene().branch(doc.edit.index))
        if (doc.edit.scene().objects[i].name == "New") added = i;
    if (added < 0) return fail("Nested Apply did not restore the added child");
    doc.edit.scene().erase(added);
    if (auto s = Origin::apply(doc); !s) return s;
    definition = OriginLibrary(doc).load(*leaf);
    if (!definition || definition->objects.size() != 2 ||
        std::ranges::count(doc.edit.scene().objects, std::string_view("Stem only"), &Object::name) != 1)
        return fail("Nested Apply deleted a parent-only child or lost the local deletion");
    Scene mixed{"Origin", {}};
    mixed.append({"Overlay", "Rectangle", 20, 20, 4, 4, "#abcdef"});
    auto bytes = serialize(mixed, "json");
    if (!bytes) return fail(bytes.error());
    const auto name = "Mixed.origin.json";
    if (auto s = Creator::create(doc.originFile(name), *bytes); !s) return s;
    doc.edit.data.scenes.push_back({"Third", {}});
    doc.edit.page = 2;
    if (auto s = Origin::insert(doc, name); !s) return s;
    doc.edit.object()->x += 10;
    OriginSession preview;
    if (auto s = preview.open(doc, name); !s) return s;
    if (preview.cameraId >= 0 || doc.edit.scene().spatial()) return fail("Unexpected camera in 2D Origin");
    preview.document.store();
    preview.document.edit.scene().append({"Cube", "Cube", 0, 0, 100, 100, "#ffffff"}, 0);
    if (auto s = preview.sync(); !s) return s;
    if (preview.cameraId < 0 || !preview.document.edit.scene().spatial() || !doc.edit.scene().spatial())
        return fail("Missing camera after adding a 3D child to a 2D Origin");
    if (doc.edit.scene().objects[1].x != 0) return fail("Mixed Origin converted pixels into world units");
    preview.document.store();
    preview.document.edit.scene().objects[1].width = 200;
    preview.document.edit.scene().objects[1].x = 75;
    if (auto s = preview.sync(); !s) return s;
    if (doc.edit.scene().objects[1].x != 75 || doc.edit.scene().objects[0].x != 30)
        return fail("Mixed Origin lost a child edit or moved its parent");
    auto asset = OriginLibrary(doc).load(name);
    if (!asset || asset->objects.size() != 2 || asset->spatial() || asset->objects[1].width != 200)
        return fail("Mixed Origin saved the preview camera or lost its edits");
    doc.edit.data.scenes.push_back({"Fourth", {}});
    doc.edit.page = 3;
    if (auto s = Origin::insert(doc, name); !s) return s;
    if (doc.edit.scene().objects.size() != 3 || !doc.edit.scene().spatial())
        return fail("Inserting mixed Origin did not create a scene camera");
    auto duplicate = doc.edit.scene();
    duplicate.append({"Overlay in world", "Rectangle", 33, 44, 4, 4, "#ffffff"}, 1);
    duplicate.append({"Label", "Rectangle", 45, 20, 4, 4, "#ffffff"}, 0);
    int copied = duplicate.duplicate(0);
    if (copied < 0 || duplicate.objects[copied].x == duplicate.objects[0].x ||
        duplicate.objects[copied + 1].x != 75 || duplicate.objects[copied + 1].y != 0 ||
        duplicate.objects[copied + 2].x != 33 || duplicate.objects[copied + 3].x != 53)
        return fail("Duplicating a mixed Origin moved objects in a different coordinate space");
    if (auto s = preview.open(doc, name); !s) return s;
    preview.document.store();
    preview.document.edit.scene().erase(1);
    if (auto s = preview.sync(); !s) return s;
    if (preview.cameraId >= 0 || preview.document.edit.scene().spatial())
        return fail("2D Origin retained the hidden camera");
    if (doc.edit.data.scenes[2].objects.size() != 2)
        return fail("Mixed Origin failed to delete a child of a moved instance");
    return {};
}
}
