#pragma once

#include "ProjectAssets.hpp"

namespace Editor {
inline Alpha::Engine::Status checkExternalAssets(const std::filesystem::path& dir) {
    namespace fs = std::filesystem;
    using namespace Alpha::Engine;
    using Path = fs::path;
    std::error_code ec;
    auto withoutCache = [&](const Path& root) {
        return fs::remove(root / "build/.alpha-asset-fingerprints", ec) && !ec;
    };
    auto transfer = [&](const Path& from, const Path& to) {
        return fs::copy_file(from, to, ec) && fs::remove(from, ec) && !ec;
    };
    const auto root = dir / "external-folder", assets = root / "assets";
    const auto old = assets / "materials/trees", moved = assets / "materials/park";
    const auto scene = assets / "scenes/Park.json", origin = assets / "origins/Oak.origin.json";
    const auto hud = assets / "ui/Hud.json", nested = assets / "ui/panels/Hud.json";
    if (!fs::create_directories(nested.parent_path(), ec)) return fail("Cannot create external move test project");
    if (!writeDocumentFile(old / "oak.png", "bark") ||
        !writeDocumentFile(old / "oak-1.png", "variation") ||
        !writeDocumentFile(root / "src/Trees.cpp", R"(sprintf(path, "materials/trees/oak-%u.png", n);)") ||
        !writeDocumentFile(old / "oak.mat", R"({"texture":"materials/trees/oak.png"})") ||
        !writeDocumentFile(scene, R"({"objects":[{"origin":"Oak.origin.json","material":"materials/trees/oak.mat"}]})") ||
        !writeDocumentFile(origin, R"({"objects":[{"name":"Oak","material":"materials/trees/oak.mat"}]})") ||
        !writeDocumentFile(assets / "ui/icons.png", "icons") ||
        !writeDocumentFile(hud, R"({"source":"./icons.png","label":"./icons.png"})"))
        return fail("Cannot prepare assets for external moves");
    AssetRegistry before;
    if (auto status = ProjectAssets::synchronize(root, before); !status) return status;
    const auto matId = before.id(old / "oak.mat"), imageId = before.id(old / "oak.png"), hudId = before.id(hud);
    fs::rename(old, moved, ec);
    if (ec) return fail(ec.message());
    fs::rename(hud, nested, ec);
    if (ec) return fail(ec.message());
    AssetRegistry after;
    if (auto status = ProjectAssets::synchronize(root, after); !status) return status;
    if (after.resolve(matId) != moved / "oak.mat" || after.resolve(imageId) != moved / "oak.png" ||
        after.resolve(hudId) != nested || !after.id(hud).empty() || fs::exists(hud) || fs::exists(old) ||
        readDocumentFile(moved / "oak.mat") != R"({"texture":"materials/park/oak.png"})" ||
        readDocumentFile(root / "src/Trees.cpp") != R"(sprintf(path, "materials/park/oak-%u.png", n);)" ||
        readDocumentFile(scene) != R"({"objects":[{"origin":"Oak.origin.json","material":"materials/park/oak.mat"}]})" ||
        readDocumentFile(origin) != R"({"objects":[{"name":"Oak","material":"materials/park/oak.mat"}]})" ||
        readDocumentFile(nested) != R"({"source":"../icons.png","label":"./icons.png"})")
        return fail("External move lost a GUID, rewrote a label or left stale asset references");
    const auto saved = readDocumentFile(root / "asset-guids.json");
    AssetRegistry reopened;
    if (auto status = ProjectAssets::synchronize(root, reopened); !status) return status;
    if (!saved || readDocumentFile(root / "asset-guids.json") != *saved || reopened.entries() != after.entries())
        return fail("Reopening changed fingerprints after external reference repair");

    const auto clean = dir / "external-clean", files = clean / "assets/textures";
    const auto first = files / "a.png", second = files / "b.png", copy = files / "copy.png";
    const auto material = clean / "assets/materials/cloud.mat";
    const std::string id = "147caa02-7ac3-4d92-bb67-cda6f5d44c58";
    if (!writeDocumentFile(first, "cloud") ||
        !writeDocumentFile(material, R"({"texture":"textures/a.png"})") ||
        !writeDocumentFile(clean / "asset-guids.json", "{\"" + id + "\":\"assets/textures/a.png\"}"))
        return fail("Cannot prepare legacy asset registry");
    AssetRegistry legacy;
    if (auto status = ProjectAssets::synchronize(clean, legacy); !status) return status;
    if (legacy.resolve(id) != first || !withoutCache(clean) || !transfer(first, second))
        return fail("Legacy registry lost its GUID or cannot simulate a clean external move");
    AssetRegistry recovered;
    if (auto status = ProjectAssets::synchronize(clean, recovered); !status) return status;
    if (recovered.resolve(id) != second || readDocumentFile(material) != R"({"texture":"textures/b.png"})" ||
        !fs::copy_file(second, copy, ec)) return fail("Copy and delete lost the asset after clearing the cache");
    AssetRegistry copied;
    if (auto status = ProjectAssets::synchronize(clean, copied); !status) return status;
    if (copied.resolve(id) != second || copied.id(copy).empty() || copied.id(copy) == id ||
        readDocumentFile(material) != R"({"texture":"textures/b.png"})")
        return fail("An identical copy reused the original asset GUID or redirected a reference");
    const auto duplicateId = copied.id(copy);
    const auto duplicate = second.parent_path() / "duplicate.png";
    fs::rename(second, first, ec);
    if (ec) return fail(ec.message());
    fs::rename(copy, duplicate, ec);
    if (ec) return fail(ec.message());
    auto a = AssetFingerprint::read(first), b = AssetFingerprint::read(duplicate);
    if (!a || !b) return fail("Missing external rename fixtures");
    if (!a->identity.empty() && !b->identity.empty() && a->identity != b->identity) {
        AssetRegistry matched;
        if (auto result = ProjectAssets::synchronize(clean, matched); !result) return result;
        if (matched.resolve(id) != first || matched.resolve(duplicateId) != duplicate)
            return fail("Renamed identical assets lost their native identities");
    }

    const auto concurrent = dir / "external-concurrent";
    const auto original = concurrent / "assets/first.png", renamed = concurrent / "assets/second.png";
    const auto movedAgain = concurrent / "assets/third.png", ref = concurrent / "assets/ui.json";
    if (!writeDocumentFile(original, "original") || !writeDocumentFile(ref, R"({"sprite":"first.png"})") ||
        !ProjectAssets::synchronize(concurrent)) return fail("Cannot set up concurrent move");
    const auto snapshotBefore = readDocumentFile(concurrent / "asset-guids.json");
    fs::rename(original, renamed, ec);
    if (ec) return fail(ec.message());
    AssetMovePlan plan;
    AssetRegistry pending;
    ProjectTreeModel model(concurrent);
    if (auto status = plan.inspect(concurrent, pending); !status) return status;
    fs::rename(renamed, movedAgain, ec);
    if (ec || plan.commit(model) || readDocumentFile(ref) != R"({"sprite":"first.png"})" ||
        readDocumentFile(concurrent / "asset-guids.json") != snapshotBefore || !fs::exists(movedAgain))
        return fail("An obsolete move plan changed the registry or the files");
    if (!ProjectAssets::synchronize(concurrent) || readDocumentFile(ref) != R"({"sprite":"third.png"})")
        return fail("Could not recover from a second external rename");

    const auto ambiguous = dir / "external-ambiguous", folder = ambiguous / "assets";
    const auto references = folder / "paths.json", registry = ambiguous / "asset-guids.json";
    constexpr std::string_view paths = R"({"files":["a.png","b.png","unique.png"]})";
    if (!writeDocumentFile(folder / "a.png", "duplicate") || !writeDocumentFile(folder / "b.png", "duplicate") ||
        !writeDocumentFile(folder / "unique.png", "third") || !writeDocumentFile(references, paths))
        return fail("Cannot prepare ambiguous asset project");
    AssetRegistry originals;
    if (auto status = ProjectAssets::synchronize(ambiguous, originals); !status) return status;
    const auto snapshot = readDocumentFile(registry);
    if (!snapshot || !withoutCache(ambiguous) || !transfer(folder / "a.png", folder / "x.png") ||
        !transfer(folder / "b.png", folder / "y.png") || !transfer(folder / "unique.png", folder / "z.png"))
        return fail("Cannot prepare ambiguous external moves");
    AssetRegistry rejected;
    if (ProjectAssets::synchronize(ambiguous, rejected) || readDocumentFile(registry) != *snapshot ||
        readDocumentFile(references) != paths || readDocumentFile(folder / "x.png") != "duplicate" ||
        readDocumentFile(folder / "y.png") != "duplicate" || readDocumentFile(folder / "z.png") != "third")
        return fail("Ambiguous external moves replaced the registry or partially changed references");
    return {};
}
}
