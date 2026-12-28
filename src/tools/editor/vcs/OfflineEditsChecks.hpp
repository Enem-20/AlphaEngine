#pragma once
#include "../project/Project.hpp"
#include "../project/FileMoves.hpp"
#include "OfflineEdits.hpp"
#include <chrono>

namespace Editor::Vcs {
inline Status checkOfflineTree(const std::filesystem::path& root, const std::filesystem::path& cache) {
    using namespace Alpha::Engine;
    namespace fs = std::filesystem;
    std::error_code ec;
    const auto folder = root / "source", dest = root / "dest";
    if (!fs::create_directory(folder, ec) || !fs::create_directory(dest, ec))
        return fail("Offline tree fixture unavailable");
    constexpr auto writers = fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write;
    auto readOnly = [&](const fs::path& path) {
        return (fs::status(path, ec).permissions() & writers) == fs::perms::none && !ec;
    };
    auto create = [&](const fs::path& path, std::string_view bytes) {
        if (!createDocumentFile(path, bytes)) return false;
        fs::permissions(path, writers, fs::perm_options::remove, ec);
        return !ec && readOnly(path);
    };
    const auto first = folder / "one.lua", second = folder / "two.lua", blocked = folder / "exclusive.txt";
    if (!create(first, "one") || !create(second, "two") || !createDocumentFile(blocked, "exclusive"))
        return fail("Offline tree test files");
    ProjectTreeModel tree(root);
    fs::path moved;
    if (!OfflineEdits::exclusive(root, blocked, true) || tree.move(folder, dest, moved) || tree.remove(folder, true) ||
        tree.remove(blocked, false) || !readOnly(first) || !readOnly(second) || !fs::exists(blocked))
        return fail("Exclusive file inside moved or deleted folder");
    const auto target = dest / first.filename();
    if (!OfflineEdits::exclusive(root, blocked, false) || !OfflineEdits::exclusive(root, target, true) ||
        tree.move(first, dest, moved) || !readOnly(first) || !OfflineEdits::exclusive(root, target, false))
        return fail("Moved onto an absent but exclusive destination");
    FileMoves::Entry moves[]{{first, target}, {second, dest / second.filename()}};
    auto restored = [&] {
        return readOnly(first) && readOnly(second) && !fs::exists(target) &&
               !OfflineEdits::original(root, "source/one.lua", cache) &&
               !OfflineEdits::original(root, "source/two.lua", cache);
    };
    if (!OfflineEdits::exclusive(root, second, true) || FileMoves::apply(tree, moves) || !restored() ||
        !OfflineEdits::exclusive(root, second, false))
        return fail("Exclusive second file did not roll back a move");
    if (FileMoves::apply(tree, moves, []() -> Status { return fail("Simulated relinking failure"); }) || !restored())
        return fail("Failed reference update left a partial move");
    if (!tree.rename(first, "renamed.lua", moved) || moved != folder / "renamed.lua" || readOnly(moved) ||
        readDocumentFile(moved) != "one" || OfflineEdits::original(root, "source/one.lua", cache) != "one")
        return fail("Renaming a read-only file lost the local original");
    if (!tree.remove(second, false) || fs::exists(second) ||
        OfflineEdits::original(root, "source/two.lua", cache) != "two")
        return fail("Deleting a read-only file lost the local original");
    if (!create(second, "new") || !tree.move(folder, dest, moved) || !fs::exists(moved / "two.lua") ||
        OfflineEdits::original(root, "source/two.lua", cache) != "new" || !create(moved / "nested.lua", "keep") ||
        !tree.remove(moved, true) || fs::exists(moved) ||
        OfflineEdits::original(root, "dest/source/nested.lua", cache) != "keep")
        return fail("Moving or deleting a directory lost a local original");
    TreeEdits pending(root);
    const auto late = dest / "late.txt";
    if (!create(dest / "before.lua", "saved") || !pending.prepare(dest) || !createDocumentFile(late, "appeared") ||
        pending.erase() || readDocumentFile(late) != "appeared" ||
        OfflineEdits::original(root, "dest/before.lua", cache) != "saved")
        return fail("Interrupted deletion lost an original or deleted a newly arrived file");
    return {};
}

inline Status checkOfflineScenes(const std::filesystem::path& root, const std::filesystem::path& cache) {
    using namespace Alpha::Engine;
    namespace fs = std::filesystem;
    std::error_code ec;
    auto index = root / "assets/scenes.json", file = root / "assets/scenes/Untitled.json";
    auto origin = root / "assets/origins/Test.origin.json";
    Editor::Document setup(index);
    if (auto status = setup.save(); !status) return status;
    auto indexBefore = readDocumentFile(index), fileBefore = readDocumentFile(file);
    if (!indexBefore || !fileBefore || !fs::create_directory(origin.parent_path(), ec) ||
        !createDocumentFile(origin, "{}"))
        return fail("Offline scene setup");
    for (auto& path : {index, file, origin}) {
        fs::permissions(path, fs::perms::owner_write, fs::perm_options::remove, ec);
        if (ec) return fail("Offline scene permission setup");
    }
    Editor::Document document(index);
    if (auto status = document.load(); !status) return status;
    if (!document.origin("Test.origin.json")) return fail("Offline origin load");
    document.edit.origins["Test.origin.json"] = "{ }";
    document.edit.scene().canvasWidth = 640;
    document.edit.data.scenes.push_back({"Second", {}});
    if (auto status = document.save(); !status) return status;
    auto captured = [&](const auto& path, const auto& original) {
        auto key = AssetFingerprint::hash(path.lexically_relative(root).generic_string());
        auto blob =
            LocalArchive(root, cache).folder() / "edits" / (key + "-" + AssetFingerprint::hash(original) + ".original");
        return readDocumentFile(blob).value_or("") == original &&
               OfflineEdits::original(root, path.lexically_relative(root), cache).value_or("") == original;
    };
    Editor::Document reopened(index);
    if (!captured(index, *indexBefore) || !captured(file, *fileBefore) || !captured(origin, "{}") ||
        readDocumentFile(origin).value_or("") != "{ }" || !reopened.load() || reopened.edit.data.scenes.size() != 2 ||
        reopened.edit.scene().canvasWidth != 640)
        return fail("Offline scene or index save");
    auto saved = readDocumentFile(file);
    reopened.store();
    reopened.edit.scene().canvasWidth = 800;
    if (!saved || !fs::remove(root / "assets/scenes/Second.json", ec) || reopened.save() || !reopened.dirty ||
        readDocumentFile(file).value_or("") != *saved)
        return fail("Deleted scene left a partial project save");
    return {};
}
inline Status checkOfflineEdits() {
    using namespace Alpha::Engine;
    namespace fs = std::filesystem;
    std::error_code ec;
    auto base = fs::temp_directory_path(ec) /
                ("alpha-offline-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if (ec || !fs::create_directory(base, ec)) return fail("Offline test folder unavailable");
    struct Fixture {
        fs::path dir;
        ~Fixture() {
            std::error_code error;
            (void)OfflineEdits::set(dir / "game", false, dir / "cache");
            for (const auto& name : {"a.lua", "b.lua", "assets/scenes.json", "assets/scenes/Untitled.json",
                                     "assets/origins/Test.origin.json"})
                fs::permissions(dir / "game" / name, fs::perms::owner_write, fs::perm_options::add, error);
            fs::remove_all(dir, error);
        }
    } cleanup{base};
    auto root = base / "game", cache = base / "cache";
    if (!fs::create_directory(root, ec)) return fail("Offline test project unavailable");
    root = fs::canonical(root, ec);
    auto first = root / "a.lua", other = root / "b.lua";
    if (!createDocumentFile(first, "original") || !createDocumentFile(other, "locked"))
        return fail("Offline test files");
    auto readOnly = [&](auto& p) {
        return (fs::status(p, ec).permissions() & fs::perms::owner_write) == fs::perms::none;
    };
    auto writers = fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write;
    for (auto& p : {first, other})
        fs::permissions(p, writers, fs::perm_options::remove, ec);
    if (ec || OfflineEdits::enabled(root, cache) || OfflineEdits::bound(root))
        return fail("Unexpected workspace binding");
    auto blocked = OfflineEdits::write(first, "original", "bad");
    if (blocked || blocked.error().contains("Perforce") || fs::exists(cache, ec) || !readOnly(first))
        return fail("Ordinary read-only file must not trigger Perforce");
#ifndef _WIN32
    for (auto permission : {fs::perms::group_write, fs::perms::others_write}) {
        fs::permissions(first, permission, fs::perm_options::add, ec);
        if (ec || !OfflineEdits::write(first, "original", "original") || !readOnly(first) ||
            (fs::status(first, ec).permissions() & permission) == fs::perms::none || fs::exists(cache, ec))
            return fail("Shared writable files must retain normal permissions");
        fs::permissions(first, permission, fs::perm_options::remove, ec);
    }
#endif
    if (!OfflineEdits::exclusive(root, "b.lua", true) || fs::exists(cache, ec) ||
        !OfflineEdits::set(root, true, cache) || !OfflineEdits::enabled(root, cache) || !OfflineEdits::bound(root) ||
        OfflineEdits::bound(base) || !readOnly(first) || !readOnly(other))
        return fail("Perforce workspace binding or permissions");
    auto original = [&]() { return OfflineEdits::original(root, "a.lua", cache); };
    ProjectChange changes[]{{first, "original", "new"}, {other, "locked", "conflict"}};
    if (ProjectChanges::commit(root, changes) || !readOnly(first) || !readOnly(other) ||
        readDocumentFile(first).value_or("") != "original" || original())
        return fail("Exclusive Perforce file did not roll back the batch");
    if (OfflineEdits::write(first, "stale", "bad") || !readOnly(first) ||
        !OfflineEdits::write(first, "original", "local") || readOnly(first) ||
        readDocumentFile(first).value_or("") != "local")
        return fail("Offline original or writable copy");
    auto blob = LocalArchive(root, cache).folder() / "edits" /
                (AssetFingerprint::hash("a.lua") + "-" + AssetFingerprint::hash("original") + ".original");
    if (readDocumentFile(blob).value_or("") != "original" || original().value_or("") != "original" ||
        !OfflineEdits::write(first, "local", "again") || original().value_or("") != "original")
        return fail("Local original lost on subsequent writes");
    OfflineEdits::release();
    if (OfflineEdits::active() || OfflineEdits::bound(root) || original().value_or("") != "original" ||
        !OfflineEdits::enabled(root, cache) || !OfflineEdits::bound(root))
        return fail("Workspace release removed local data");
    fs::permissions(first, writers, fs::perm_options::remove, ec);
    changes[0].before = "again";
    if (ec || ProjectChanges::commit(root, changes) || original().value_or("") != "original" || !readOnly(first) ||
        !OfflineEdits::write(first, "again", "local") || original().value_or("") != "again" ||
        readDocumentFile(blob).value_or("") != "original")
        return fail("A new read-only revision must advance only after commit");
    fs::permissions(other, fs::perms::owner_write, fs::perm_options::add, ec);
    if (ec || OfflineEdits::write(other, "locked", "bad")) return fail("Writable exclusive file bypassed checkout");
    if (!OfflineEdits::exclusive(root, other, false) || !OfflineEdits::write(other, "locked", "ok"))
        return fail("Exclusive lock did not clear");
    auto link = root / "link";
    fs::create_symlink(first, link, ec);
    if (!ec && OfflineEdits::write(link, "local", "bad")) return fail("Accepted symbolic link");
    if (auto status = checkOfflineTree(root, cache); !status) return status;
    if (auto status = checkOfflineScenes(root, cache); !status) return status;
    auto pointer = blob.parent_path() / (AssetFingerprint::hash("a.lua") + ".current");
    if (!fs::remove(first, ec) || original().value_or("") != "again" ||
        OfflineEdits::original(root, "../game/a.lua", cache) || OfflineEdits::original(root, first, cache) ||
        !writeDocumentFile(pointer, "../other") || original())
        return fail("Unsafe local original lookup");
    if (!OfflineEdits::set(root, false, cache) || OfflineEdits::enabled(root, cache) ||
        readDocumentFile(blob).value_or("") != "original")
        return fail("Disabling erased offline copy");
    return {};
}
} // namespace Editor::Vcs
