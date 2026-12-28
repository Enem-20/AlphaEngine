#pragma once
#include "ModelDiff.hpp"
#include <Alpha/Engine/Authoring/ModelImport.hpp>

namespace Editor::Vcs {
inline Status checkModelDiff() {
    constexpr std::string_view obj="v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";
    constexpr std::string_view reordered="v 1 0 0\nv 0 1 0\nv 0 0 0\nf 1 2 3\n";
    constexpr std::string_view moved="v 0 0 0\nv 2 0 0\nv 0 1 0\nf 1 2 3\n";
    ModelDiff model;
    if (ModelDiff::supports("bad.obj.txt") || !ModelDiff::supports("avatar.FBX") ||
        !ModelDiff::supports("actor.GLB") || model.load("no.amesh","bad",{}) || model.load("a.obj",{},{}))
        return fail("Mesh comparison format validation");
    if (auto s=model.load("ship.OBJ",obj,reordered); !s) return s;
    auto result=model.stats();
    if (result.before.triangles!=1 || result.after.triangles!=1 || result.before.changedTriangles ||
        result.after.changedTriangles || result.before.changedVertices || result.after.changedVertices)
        return fail("Mesh comparison should be independent of vertex enumeration");
    if (auto s=model.load("ship.obj",obj,moved); !s) return s;
    result=model.stats();
    if (result.before.changedTriangles!=1 || result.after.changedTriangles!=1 ||
        result.before.changedVertices!=1 || result.after.changedVertices!=1)
        return fail("Moving one corner did not change just one vertex per side");
    Authoring::ModelImport::Buffer data;
    data.vertices={{0,0,0},{1,0,0},{0,1,0},{1,1,0}};
    data.indices={0,1,2,2,1,3};
    auto first=data.encode();
    data.indices={1,3,2,0,1,2};
    if (!model.load("mesh.amesh",first,data.encode()) || model.stats().after.changedTriangles)
        return fail("Reordered triangles or cyclic indices counted as changes");
    data.indices={2,3,1,0,1,2};
    if (!model.load("mesh.amesh",first,data.encode()) || model.stats().after.changedTriangles!=1)
        return fail("Reversed triangle winding was not detected");
    data.indices={0,1,2,2,1,3};
    data.vertices[1].u=.5f;
    if (!model.load("mesh.amesh",first,data.encode()) || model.stats().before.changedVertices!=1 ||
        model.stats().after.changedTriangles!=2) return fail("UV edits missing from geometry comparison");
    if (!model.load("new.obj",{},obj) || model.stats().after.changedTriangles!=1 ||
        model.stats().before.vertices || !model.load("old.obj",obj,{}) ||
        model.stats().before.changedVertices!=3 || model.stats().after.vertices)
        return fail("One-sided mesh comparison");
    if (model.load("bad.amesh","short",{}) || model.stats().before.changedVertices!=3)
        return fail("Invalid mesh replaced the previous comparison");
    return {};
}
}
