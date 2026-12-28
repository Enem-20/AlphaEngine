#pragma once

#include "OriginSession.hpp"

namespace Editor {
inline Status checkNestedOrigins(const std::filesystem::path& dir) {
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
