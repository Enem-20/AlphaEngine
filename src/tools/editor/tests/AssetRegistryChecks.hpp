#pragma once

#include "AssetRegistry.hpp"
#include <array>

namespace Editor {
inline Alpha::Engine::Status checkAssetRegistry(const std::filesystem::path& dir) {
    namespace fs = std::filesystem;
    using namespace Alpha::Engine;
    std::error_code ec;
    const auto root = dir / "guid-project";
    if (!fs::create_directories(root, ec)) return fail("Cannot create asset registry test directory");
    const auto file = root / "asset-guids.json";
    const auto leaf = root / "assets/art/leaf.png", old = leaf.parent_path(), tree = root / "assets/tree";
    const auto ui = root / "src/ui/menu.lua", script = root / "src/scripts/lua/start.lua";
    const auto screen = root / "src/ui.lua", ignored = root / "src/main.cpp";
    AssetRegistry registry;
    if (!registry.load(root) || !registry.entries().empty() || registry.change() || fs::exists(file))
        return fail("Empty project generated an asset registry");
    if (!AssetRegistry::managed("assets") || !AssetRegistry::managed("src/ui") ||
        !AssetRegistry::managed("src/scripts/lua") || !AssetRegistry::managed("src/ui.lua") ||
        AssetRegistry::managed("src/ui2/test") || AssetRegistry::managed("assets/../outside") ||
        AssetRegistry::managed("src/ui.lua/other") || AssetRegistry::managed(root / "assets"))
        return fail("Asset directory boundaries changed");
    for (const auto& path : {leaf, ui, script, screen, ignored})
        if (auto status = writeDocumentFile(path, "same bytes"); !status) return status;
    if (auto result = registry.refresh(); !result) return result;
    const auto id = registry.id(leaf);
    auto create = registry.change();
    if (registry.entries().size() != 4 || !registry.id(ignored).empty() || registry.id("assets/art/leaf.png") != id ||
        id.size() != 36 || id[14] != '4' || !std::string_view("89ab").contains(id[19]) || !create ||
        create->kind != ProjectChange::Kind::Create || create->path != file || fs::exists(file))
        return fail("Incorrect initial asset index");
    for (const auto& [path, guid] : registry.entries())
        if (registry.resolve(guid) != path) return fail("Asset GUID does not resolve to the original file");
    auto save = [&](const ProjectChange& change) { return ProjectChanges::commit(root, {&change, 1}); };
    if (auto result = save(*create); !result) return result;
    registry.accepted(*create);
    if (registry.change() || save(*create)) return fail("Asset registry creation was not exclusive");
    if (!registry.load(root) || registry.change() || registry.id(leaf) != id)
        return fail("Reload changed asset identity");
    const auto copy = root / "assets/copy.png";
    if (auto result = writeDocumentFile(copy, "same bytes"); !result) return result;
    if (!registry.refresh() || registry.id(copy).empty() || registry.id(copy) == id)
        return fail("Copy reused the original GUID");
    auto next = registry;
    const auto moved = tree / leaf.filename(), renamed = tree / u8"Лист.png";
    const auto other = root / "assets/other.png";
    std::array moves{std::pair{old, tree}, std::pair{copy, moved}};
    if (next.move(moves) || next.entries() != registry.entries())
        return fail("Batch collision was not atomic");
    moves[1] = {leaf, other};
    if (next.move(moves) || next.entries() != registry.entries())
        return fail("Accepted a nested move as two independent moves");
    moves[1] = {copy, other};
    if (!next.move(moves) || next.resolve(id) != moved || next.id(other) != registry.id(copy) ||
        next.id(ui) != registry.id(ui))
        return fail("Batch asset move reassigned a GUID");
    next = registry;
    if (next.move(leaf, copy) || next.move(old, old / "child") || next.add("assets/COPY.png") ||
        next.add("assets/copy.png/child") || next.add("assets/../outside") || next.entries() != registry.entries())
        return fail("Asset collision changed the pending index");
    if (!next.move(old, tree) || !next.move(moved, renamed) || !next.id(leaf).empty() ||
        next.resolve(id) != renamed || registry.resolve(id) != leaf)
        return fail("Asset move lost the file or modified its snapshot");
    auto change = next.change();
    if (!change || change->before != create->after || change->kind != ProjectChange::Kind::Edit)
        return fail("Asset move lost the original registry bytes");
    if (auto status = writeDocumentFile(file, "external"); !status) return status;
    if (save(*change) || readDocumentFile(file) != "external" || next.load(root) || next.resolve(id) != renamed)
        return fail("Asset GUID conflict replaced an external edit or discarded the index");
    if (auto status = writeDocumentFile(file, create->after); !status) return status;
    fs::rename(old, tree, ec);
    if (ec) return fail(ec.message());
    fs::rename(moved, renamed, ec);
    if (ec) return fail(ec.message());
    if (auto status = save(*change); !status) return status;
    if (!registry.load(root) || registry.change() || registry.entries() != next.entries())
        return fail("Asset tree rename did not survive reloading");
    if (!registry.erase(tree) || !registry.resolve(id).empty() || registry.id(copy).empty() ||
        !registry.add(renamed) || registry.id(renamed) == id)
        return fail("Recreated asset reused a deleted GUID");
    if (!registry.move(copy, "assets/Copy.png") || registry.id("assets/Copy.png") != next.id(copy))
        return fail("Case-only rename lost the GUID");
    for (const auto& invalid : {"{\"bad\":\"assets/a\"}", "[]",
                                "{\"00000000-0000-4000-8000-000000000000\":\"assets/../outside\"}",
                                "{\"00000000-0000-4000-8000-000000000000\":\"assets/a\","
                                "\"00000000-0000-4000-8000-000000000001\":\"assets/A\"}"}) {
        if (auto status = writeDocumentFile(file, invalid); !status) return status;
        if (registry.load(root)) return fail("Corrupt asset registry accepted");
    }
    return {};
}
}
