#pragma once

#include "Project.hpp"
#include "AssetMovePlan.hpp"
#include <array>

namespace Editor {
inline Status checkAssetMoves(const std::filesystem::path& dir) {
    namespace fs = std::filesystem;
    const auto root = dir / "move-project";
    const auto assets = root / "assets", registry = root / "asset-guids.json";
    const auto leaves = assets / "textures/leaves", art = assets / "textures/art";
    const auto sprites = assets / "materials/sprites";
    const auto mat = sprites / "Oak.mat", sprite = sprites / "Oak.sprite.json";
    const auto newMat = sprites / "Birch.mat", newSprite = sprites / "Birch.sprite.json";
    const auto index = assets / "scenes.json", scene = assets / "scenes/Park.json";
    const auto origin = assets / "origins/Oak.origin.json";
    const auto nestedScene = assets / "scenes/forest/Park.json";
    const auto nestedOrigin = assets / "origins/trees/Oak.origin.json";
    std::error_code ec;
    if (!fs::create_directories(root, ec)) return fail("Cannot create asset move test directory");
    for (const auto& path : {nestedScene, nestedOrigin})
        if (!fs::create_directories(path.parent_path(), ec)) return fail(ec.message());
    const std::map<fs::path, std::string> files{
        {leaves / "oak.png", "tree"}, {leaves / "detail/leaf.png", "leaf"},
        {mat, R"({"texture":"textures/leaves/oak.png","name":"textures/leaves/oak.png"})"},
        {sprite, R"({"texture":"textures/leaves/detail/leaf.png","label":"textures/leaves/oak.png"})"},
        {index, R"({"scenes":["scenes/Park.json"]})"},
        {scene, R"({"name":"Park","objects":[{"name":"materials/sprites/Oak.mat","role":"Rectangle","x":0,"y":0,"width":1,"height":1,"color":"#ffffff","material":"materials/sprites/Oak.mat","origin":"Oak.origin.json"}]})"},
        {origin, R"({"objects":[{"name":"Oak","material":"materials/sprites/Oak.mat"}]})"},
        {root / "src/ui.lua", "return {label='textures/leaves/oak.png',sprite='textures/leaves/oak.png'}"}
    };
    for (const auto& [path, content] : files)
        if (auto status = writeDocumentFile(path, content); !status) return status;
    AssetRegistry before;
    if (auto status = before.load(root); !status) return status;
    auto initial = before.change();
    if (!initial) return fail("Missing initial asset index");
    if (auto status = ProjectChanges::commit(root, {&*initial, 1}); !status) return status;
    ProjectTreeModel model(root);
    AssetMovePlan plan;
    auto prepare = [&](const fs::path& from, const fs::path& to) {
        const FileMoves::Entry move{from, to};
        return plan.prepare(root, {&move, 1});
    };
    if (prepare(leaves / "oak.png", leaves / "detail/leaf.png") ||
        prepare(leaves, root / "outside") || prepare(leaves, dir / "outside") ||
        prepare(scene, assets / "Park.json") || prepare(origin, assets / "Oak.origin.json") ||
        prepare(sprite, assets / "materials/Birch.sprite.json") || prepare(registry, root / "new.json"))
        return fail("Accepted an asset collision, reserved file or move outside its scope");
    if (auto status = prepare(sprite, newSprite); !status) return status;
    if (plan.moves().size() != 2 || FileMoves::destination(plan.moves(), mat) != newMat)
        return fail("Moving a sprite did not include its material");
    const std::array<FileMoves::Entry, 2> split{{{mat, newMat}, {sprite, sprites / "Pine.sprite.json"}}};
    if (plan.prepare(root, split)) return fail("Allowed conflicting destinations for a sprite and its material");
    const std::array<FileMoves::Entry, 4> moves{{
        {leaves, art}, {mat, newMat}, {scene, nestedScene}, {origin, nestedOrigin}
    }};
    if (auto status = plan.prepare(root, moves); !status) return status;
    if (!plan.links() || plan.moves().size() != moves.size() + 1 ||
        FileMoves::destination(plan.moves(), sprite) != newSprite || plan.changes().size() < 3 ||
        readDocumentFile(registry) != initial->after)
        return fail("Incomplete multi-asset move plan or registry changed during preview");
    struct Conflict {
        fs::path path;
        bool injected{};
        std::size_t restored{};
    };
    const auto original = plan.changes()[1].path;
    if (!files.contains(original)) return fail("Missing relocation conflict target");
    Conflict conflict{FileMoves::destination(plan.moves(), original)};
    auto inject = [](void* context, ProjectChangePhase phase, std::size_t count, std::size_t) {
        auto& state = *static_cast<Conflict*>(context);
        if (phase == ProjectChangePhase::Write && count == 1)
            state.injected = bool(writeDocumentFile(state.path, "external edit"));
        if (phase == ProjectChangePhase::Rollback) state.restored = count;
    };
    if (plan.commit(model, inject, &conflict) || !conflict.injected || conflict.restored != 1 ||
        readDocumentFile(registry) != initial->after)
        return fail("Asset move did not roll back a concurrent edit");
    for (const auto& [path, bytes] : files)
        if (readDocumentFile(path) != (path == original ? "external edit" : bytes))
            return fail("Asset rollback lost file contents or overwrote the concurrent edit");
    for (const auto& [from, to] : plan.moves())
        if (!fs::exists(from) || fs::exists(to)) return fail("Partial directory move survived rollback");
    if (auto status = writeDocumentFile(original, files.at(original)); !status) return status;
    if (auto status = plan.prepare(root, moves); !status) return status;
    if (auto status = plan.commit(model); !status) return status;
    AssetRegistry after;
    if (auto status = after.load(root); !status) return status;
    if (after.change() || after.entries().size() != before.entries().size())
        return fail("Asset move left pending GUID repairs");
    for (const auto& [path, guid] : before.entries())
        if (after.resolve(guid) != FileMoves::destination(plan.moves(), path))
            return fail("Move changed a persisted asset GUID");
    for (const auto& [from, to] : plan.moves())
        if (fs::exists(from) || !fs::exists(to)) return fail("Move left an old path or lost its target");
    if (readDocumentFile(art / "oak.png") != "tree" || readDocumentFile(art / "detail/leaf.png") != "leaf" ||
        readDocumentFile(newMat) != R"({"texture":"textures/art/oak.png","name":"textures/leaves/oak.png"})" ||
        readDocumentFile(newSprite) != R"({"texture":"textures/art/detail/leaf.png","label":"textures/leaves/oak.png"})" ||
        readDocumentFile(root / "src/ui.lua") != "return {label='textures/leaves/oak.png',sprite='textures/art/oak.png'}" ||
        readDocumentFile(index) != R"({"scenes":["scenes/forest/Park.json"]})" ||
        readDocumentFile(nestedOrigin) != R"({"objects":[{"name":"Oak","material":"materials/sprites/Birch.mat"}]})")
        return fail("Moved references changed labels or lost a nested asset");
    Document reopened(index);
    if (auto status = reopened.load(); !status) return status;
    const auto& objects = reopened.edit.scene().objects;
    if (objects.size() != 1 || objects[0].name != "materials/sprites/Oak.mat" ||
        objects[0].material != "materials/sprites/Birch.mat" || objects[0].origin != "trees/Oak.origin.json" ||
        reopened.originFile(objects[0].origin) != nestedOrigin)
        return fail("Reopened scene lost a nested Origin or material reference");
    return {};
}
}
