#pragma once
#include "SceneEdits.hpp"
#include "ComponentAttachment.hpp"
#include "InspectorEdit.hpp"
#include "OriginMerge.hpp"

namespace Editor {
inline Status checkSceneComposition(const std::filesystem::path& dir) {
    Document doc(dir / "scenes.json");
    auto& selection = doc.edit;
    SceneEdits edits{doc};
    const int label = edits.addObject(false, false);
    if (selection.scene().objects[label].renderable() || selection.scene().spatial())
        return fail("New 2D entity has an implicit renderer or camera");
    const int solid = edits.addObject(false, true);
    if (selection.scene().objects.size() != 3 || !selection.scene().mixed() ||
        selection.scene().camera() != 1 || selection.scene().objects[solid].renderable())
        return fail("Missing camera or extra geometry after adding a 3D entity");
    doc.undo();
    if (selection.scene().objects.size() != 1 || selection.scene().spatial())
        return fail("Undo left an implicit camera");
    doc.undo(true);
    auto node = [&](int index) -> Object& { return selection.scene().objects[index]; };
    using Attachment = ComponentAttachment;
    if (Attachment::apply(doc, node(label), {"Primitive3D"}) ||
        Attachment::apply(doc, node(solid), {"Rectangle"}) ||
        Attachment::apply(doc, node(solid), {"Transform3D"}))
        return fail("Wrong transform or renderer accepted");
    if (auto s = Attachment::apply(doc, node(label), {"Rectangle"}); !s) return s;
    if (auto s = Attachment::apply(doc, node(solid), {"Primitive3D"}); !s) return s;
    node(solid).parts.shape = "Pyramid";
    node(solid).color = "#913322";
    node(solid).height = 175;
    node(solid).scaleZ = .5f;
    node(solid).components.push_back({"Camera3D", {{"priority", 3}, {"verticalFov", 74.5}}});
    if (Attachment::apply(doc, node(solid), {"Primitive3D"})) return fail("Duplicate renderer accepted");
    Attachment::removeRenderer(doc, node(solid));
    if (node(solid).renderable() || !node(solid).hasCamera()) return fail("Removing shape changed camera");
    doc.undo();
    if (node(solid).legacyRole() != "Pyramid" || node(solid).height != 175 || node(solid).color != "#913322")
        return fail("Renderer undo lost data");
    const int mesh = edits.addObject(false, true);
    if (auto s = Attachment::apply(doc, node(mesh), {"MeshRenderer", {{"model", 0, "models/test.obj"}}}); !s) return s;
    node(mesh).material = "materials/test.mat";
    node(mesh).components.push_back({"MeshLod", {{"medium", 0, "models/mid.obj"}, {"mediumDistance", 12}}});
    auto position = node(mesh).placement().transform().position;
    if (node(mesh).modelAt(position) != node(mesh).model) return fail("LOD changed the near mesh");
    position.z += 13;
    if (node(mesh).modelAt(position) != "models/mid.obj") return fail("LOD failed in scene preview");
    node(label).parent = node(solid).id;
    auto previous = selection.scene();
    node(solid).x += 100;
    if (auto s = selection.scene().propagate(previous); !s) return s;
    if (node(label).x != previous.objects[label].x) return fail("3D motion moved a canvas child");
    if (auto s = doc.save(); !s) return s;
    auto source = readDocumentFile(dir / "scenes/Untitled.json");
    if (!source || source->contains("\"role\"") || !source->contains("\"Transform3D\"") ||
        !source->contains("\"Rectangle\"") || !source->contains("\"Primitive3D\"") ||
        !source->contains("\"MeshRenderer\"")) return fail("Scene not saved as components");
    SceneFiles files;
    auto reload = files.load<Project>(dir / "scenes.json", validator(nullptr));
    if (!reload) return fail(reload.error());
    auto& copy = reload->scenes.front();
    if (copy.camera() != solid || copy.objects.size() != 4 || copy.objects[solid].cameraFov() != 74.5f ||
        copy.objects[mesh].modelAt(position) != "models/mid.obj" ||
        copy.objects[mesh].model != node(mesh).model || copy.objects[mesh].material != node(mesh).material ||
        copy.objects[solid].height != 175 || copy.objects[solid].scaleZ != .5f ||
        copy.objects[label].parent != node(solid).id) return fail("Component round trip lost state");
    selection.select({1, solid}, solid);
    if (edits.eraseObject()) return fail("Removed all cameras while a model remained");
    selection.select({1, solid, mesh}, solid);
    if (!edits.eraseObject() || selection.scene().objects.size() != 1 || selection.scene().spatial() ||
        selection.scene().objects.front().parent != 0) return fail("Cannot return mixed scene to 2D");
    doc.undo();
    if (!selection.scene().mixed() || selection.scene().camera() != solid)
        return fail("Undo lost the 3D layer");
    auto record = node(solid).documentForm();
    std::ranges::reverse(record.components);
    Object restored;
    if (!restored.readDocumentForm(record) || restored.legacyRole() != "Pyramid") return fail("Order-dependent components");
    auto invalid = [&](auto component) {
        auto with = record;
        with.components.push_back(std::move(component));
        return !Object{}.readDocumentForm(std::move(with));
    };
    if (!invalid(Levels::Component{"Transform2D"}) || !invalid(Levels::Component{"MeshRenderer"}))
        return fail("Duplicate built-in component accepted");
    record.components.back().fields.push_back({"x", 0});
    if (Object{}.readDocumentForm(std::move(record))) return fail("Duplicate transform property accepted");
    selection.select({solid}, solid);
    node(solid).material = "materials/pyramid.mat";
    auto single = selection.scene();
    if (auto s = Attachment::apply(doc, node(solid), {"MeshRenderer", {{"model", 0, "models/test.obj"}}}); !s) return s;
    node(solid).material = "materials/mesh.mat";
    node(solid).height = 350;
    auto extra = node(solid).extraPrimitive();
    if (!extra || extra->material != "materials/pyramid.mat" || Attachment::apply(doc, node(solid), {"Primitive3D"}))
        return fail("Combining renderers lost the primitive or allowed duplicates");
    auto value = node(solid).placement();
    if (value.secondary.shape != Levels::Role::Pyramid || value.relativeSize().y != .5f ||
        value.secondary.color != 0x913322u || value.primitiveTransform().scale.y != 1.75f ||
        value.transform().scale.y != 3.5f) return fail("Renderer sizes or tints are not independent");
    auto update = InspectorEdit::apply(doc, InspectorField::component("Primitive3D", "height"), 2.25);
    if (!update || !*update || node(solid).height != 350 || node(solid).placement().secondary.size.y != 225.f)
        return fail("Editing a primitive changed the mesh");
    doc.undo();
    if (node(solid).placement().secondary.size.y != 175.f) return fail("Primitive field undo failed");
    if (auto s = Attachment::apply(doc, node(solid), {"CameraView", {{"channel", 2}, {"mask", 8}}}); !s) return s;
    if (auto s = Attachment::apply(doc, node(solid), {"RenderMask", {{"bits", 8}}}); !s) return s;
    if (selection.scene().camera() != 1 || node(solid).cameraMask() != 8 || node(solid).renderMask() != 8)
        return fail("Offscreen camera superseded the primary channel or lost a mask");
    if (auto s = doc.save(); !s) return s;
    if (auto s = doc.load(); !s) return s;
    if (!node(solid).extraPrimitive() || node(solid).material != "materials/mesh.mat" ||
        node(solid).extraPrimitive()->material != "materials/pyramid.mat" || node(solid).channel() != 2)
        return fail("Multiple renderers or camera settings lost during save");
    auto reordered = node(solid).documentForm();
    std::ranges::reverse(reordered.components);
    Object combined;
    if (!combined.readDocumentForm(std::move(reordered)) || !combined.extraPrimitive() ||
        combined.placement().secondary.color != 0x913322u)
        return fail("Renderer order changed the composed object");
    Attachment::removeRenderer(doc, node(solid));
    if (node(solid).rendererType() != "Primitive3D" || node(solid).legacyRole() != "Pyramid" ||
        node(solid).height != 175 || node(solid).material != "materials/pyramid.mat")
        return fail("Removing a mesh damaged its sibling renderer");
    doc.undo();
    if (auto s = Attachment::apply(doc, node(mesh), {"Primitive3D"}); !s) return s;
    if (node(mesh).model != "models/test.obj" || node(mesh).placement().secondary.shape != Levels::Role::Cube)
        return fail("Adding a primitive changed its sibling mesh");
    auto local = single.objects[solid];
    local.color = "#112233";
    if (auto status = OriginOverrides(combined).merge(single.objects[solid], local, true); !status) return status;
    if (combined.placement().secondary.color != 0x112233 || combined.color != "#ffffff" ||
        combined.model != "models/test.obj") return fail("Renderer override leaked into another renderer");
    return {};
}
}
