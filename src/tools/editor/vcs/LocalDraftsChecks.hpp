#pragma once

#include "LocalDrafts.hpp"
#include <chrono>

namespace Editor::Vcs {
inline Status checkLocalDrafts(const std::filesystem::path& temp) {
    namespace fs = std::filesystem;
    using namespace Alpha::Engine;
    using Path = fs::path;
    std::error_code ec;
    const auto parent = fs::canonical(temp, ec);
    const auto dir = parent / ("drafts-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if (ec || !fs::create_directory(dir, ec)) return fail("Cannot create local draft fixture");
    struct Cleanup {
        Path dir;
        ~Cleanup() { std::error_code ignored; fs::remove_all(dir, ignored); }
    } cleanup{dir};
    const auto root = dir / "project", other = dir / "other", edits = dir / "cache" / "edits";
    const Path name = u8"assets/сцена #1.json", file = root / name;
    constexpr std::string_view original{"a\0b", 3}, changed{"c\0d", 3};
    constexpr auto connection = "ssl:example:1666\nworkspace\nuser";
    if (!fs::create_directories(file.parent_path(), ec) || !fs::create_directory(other, ec) ||
        !createDocumentFile(file, original) || !createDocumentFile(root / "empty.txt", ""))
        return fail("Cannot create draft originals");

    LocalDrafts drafts, stale;
    drafts.bind(root, root / "edits", connection);
    if (drafts.write(name, original, changed) || fs::exists(root / "edits", ec))
        return fail("Draft cache created inside workspace");
    drafts.bind(root, edits, connection);
    stale.bind(root, edits, connection);
    if (!drafts.empty() || drafts.read(name) || !drafts.location(name).empty() ||
        drafts.write(file, original, changed) || drafts.write("../project/empty.txt", "", "x") ||
        drafts.write(".GIT/config", "", "x") || drafts.write("missing", "", "x") ||
        drafts.write(name, "old", "new") || drafts.contains(name))
        return fail("Unverified first local draft");

    constexpr auto writers = fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write;
    fs::permissions(file, writers, fs::perm_options::remove, ec);
    if (ec || !drafts.write(name, original, changed) || !drafts.contains(name) || drafts.apply(name) ||
        (fs::status(file, ec).permissions() & writers) != fs::perms::none || readDocumentFile(file) != original ||
        drafts.read(name) != changed || readDocumentFile(drafts.location(name)) != changed ||
        stale.write(name, original, "concurrent") || stale.discard(name))
        return fail("Read-only draft changed the original or another editor replaced it");
    fs::permissions(file, fs::perms::owner_write, fs::perm_options::add, ec);
    if (ec) return fail("Cannot simulate a checkout");

    stale.bind(root, edits, connection);
    if (stale.paths() != std::vector<Path>{name} || stale.read(name) != changed ||
        !drafts.write(name, changed, "next") || drafts.write(name, changed, "stale") ||
        stale.write(name, changed, "late") || stale.apply(name) || stale.discard(name) ||
        drafts.read(name) != "next" || readDocumentFile(file) != original)
        return fail("Concurrent editor lost the newer local draft");
    stale.bind(other, edits, connection);
    if (!stale.empty()) return fail("Draft escaped its project");
    stale.bind(root, edits, "other client");
    if (!stale.empty() || !stale.write(name, original, "independent") ||
        stale.location(name) == drafts.location(name) || !stale.discard(name) || drafts.read(name) != "next")
        return fail("Draft escaped its workspace binding");

    if (!writeDocumentFile(file, "external")) return fail("Cannot simulate external sync");
    auto conflict = drafts.apply(name);
    auto location = drafts.location(name).generic_u8string();
    if (conflict || !conflict.error().contains(std::string(location.begin(), location.end())) ||
        drafts.read(name) != "next" || readDocumentFile(file) != "external" ||
        !drafts.write(name, "next", original) || !drafts.write(name, original, original) ||
        drafts.read(name) != original || drafts.apply(name))
        return fail("Conflicting sync discarded a deliberate return to the original");
    if (!drafts.write(name, original, changed) || !writeDocumentFile(file, original) ||
        !drafts.write("empty.txt", "", "contents") || drafts.paths().size() != 2)
        return fail("Draft resave or empty original");
    drafts.bind(root, edits, connection);
    const auto saved = drafts.location(name);
    if (!drafts.apply(name) || !drafts.apply(name) || drafts.contains(name) || fs::exists(saved, ec) ||
        readDocumentFile(file) != changed || drafts.read("empty.txt") != "contents")
        return fail("Applying a recovered draft changed a different document");
    if (!writeDocumentFile(root / "empty.txt", "contents") || !drafts.apply("empty.txt") || !drafts.empty())
        return fail("Recovery after interrupted draft application");
    if (!drafts.write(name, changed, "") || drafts.read(name) != "" || !drafts.discard(name) ||
        !drafts.discard(name) || readDocumentFile(file) != changed)
        return fail("Discard changed the workspace or lost an empty draft");

    fs::create_hard_link(file, root / "alias", ec);
    if (!ec && (drafts.write(name, changed, "linked") || !fs::remove(root / "alias", ec)))
        return fail("Draft accepted a hard-linked original");
    fs::create_directory_symlink(file.parent_path(), root / "link", ec);
    if (!ec && drafts.write(Path("link") / name.filename(), changed, "linked"))
        return fail("Draft accepted a linked directory");
    fs::create_directory_symlink(root, dir / "cache-link", ec);
    if (!ec) {
        stale.bind(root, dir / "cache-link", connection);
        if (stale.write(name, changed, "cached") || fs::exists(root / "drafts", ec))
            return fail("Draft followed a cache link into the workspace");
    }
    if (!drafts.write(name, changed, "safe")) return fail("Cannot create draft integrity fixture");
    const auto blob = drafts.location(name);
    const auto index = blob.parent_path() / (blob.filename().string().substr(0, 16) + ".index");
    const auto record = readSaveFile(index);
    if (!record || !writeSaveFile(index, record->substr(0, 48) + "../escape"))
        return fail("Cannot simulate a damaged draft reference");
    stale.bind(root, edits, connection);
    if (!stale.empty() || stale.write(name, changed, "overwrite") || drafts.apply(name) ||
        !writeSaveFile(index, *record) || !writeDocumentFile(blob, "damaged") ||
        drafts.read(name) || drafts.apply(name) || drafts.write(name, "damaged", "overwrite") ||
        !writeDocumentFile(blob, "safe"))
        return fail("Corrupted draft was trusted or overwritten");
    const auto moved = blob.parent_path() / "saved";
    fs::rename(blob, moved, ec);
    if (ec) return fail("Cannot move draft fixture");
    fs::create_symlink(file, blob, ec);
    if (!ec && (drafts.read(name) || drafts.apply(name) || drafts.discard(name) || !fs::remove(blob, ec)))
        return fail("Draft followed a substituted link");
    fs::rename(moved, blob, ec);
    if (ec || !drafts.discard(name) || readDocumentFile(file) != changed)
        return fail("Draft integrity test damaged the original");
    drafts.bind(root, edits, connection);
    if (!drafts.empty()) return fail("Discarded drafts reappeared after restart");
    return {};
}
} // namespace Editor::Vcs
