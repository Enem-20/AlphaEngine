#include "OfflineEdits.hpp"
#include "../project/ProjectChanges.hpp"

namespace Editor {
namespace {
Alpha::Engine::Status commitWorkspace(const std::filesystem::path& root, std::span<const ProjectChange> changes,
                                      ProjectChangeDirection direction, std::stop_token stop,
                                      ProjectProgress progress, void* context) {
    using namespace Alpha::Engine;
    auto update = [&](ProjectChangePhase phase, std::size_t count) {
        if (progress) progress(context, phase, count, changes.size());
    };
    using Access = Vcs::OfflineEdits;
    const bool perforce = Access::active();
    auto matches = [&](const ProjectChange& change, ProjectChangeDirection way) {
        std::error_code error;
        if (change.creating(way)) {
            const auto parent = change.path.parent_path();
            auto relative = change.path.lexically_relative(root);
            return !relative.empty() && *relative.begin() != ".." && change.path.lexically_normal() == change.path &&
                   std::filesystem::canonical(parent, error) == parent && !error &&
                   std::filesystem::symlink_status(change.path, error).type() == std::filesystem::file_type::not_found;
        }
        const auto& expected = change.source(way);
        if (!ProjectChanges::inside(root, change.path)) return false;
        if (perforce && Access::drafted(change.path))
            return change.kind == ProjectChange::Kind::Edit && Access::read(change.path) == expected;
        if (std::filesystem::file_size(change.path, error) != expected.size() || error) return false;
        auto current = readDocumentFile(change.path);
        return current && *current == expected;
    };
    auto apply = [&](const ProjectChange& change, ProjectChangeDirection way) -> Status {
        if (!matches(change, way)) return fail("File changed during operation");
        if (change.kind == ProjectChange::Kind::Edit)
            return writeDocumentFile(change.path, change.target(way));
        if (change.creating(way)) return createDocumentFile(change.path, change.target(way));
        std::error_code ec;
        if (!std::filesystem::remove(change.path, ec)) return fail("Cannot remove file");
        return {};
    };
    auto changed = [&](const ProjectChange& change) {
        return !change.draft && !(perforce && change.kind == ProjectChange::Kind::Edit &&
                                  change.before == change.after);
    };
    // A scene or graph can update several existing read-only companions.
    // Keep their draft writes together and publish them last, so a failure
    // rolls back the ordinary saves without ever opening a file on P4.
    std::vector<Vcs::DraftSession::Update> drafts;
    std::vector<bool> redirected;
    bool structural{};
    update(ProjectChangePhase::Verify, 0);
    for (std::size_t i = 0; i < changes.size(); ++i) {
        if (stop.stop_requested()) return fail("Replacement cancelled");
        const auto& change = changes[i];
        if (!change.draft && !matches(change, direction))
            return fail("File changed since preview: " + change.path.filename().string());
        if (perforce && changed(change)) {
            if (change.kind != ProjectChange::Kind::Edit) structural = true;
            else if (Access::draftMode(change.path)) {
                if (redirected.empty()) redirected.resize(changes.size());
                redirected[i] = true;
                drafts.push_back({change.path, change.source(direction), change.target(direction)});
            }
        }
        update(ProjectChangePhase::Verify, i + 1);
    }
    if (structural && !drafts.empty())
        return fail("Check out the related files before creating or removing files.");
    std::size_t i = 0;
    auto write = [&](std::size_t index) {
        return changed(changes[index]) && (redirected.empty() || !redirected[index]);
    };
    Vcs::OfflineEdits offline;
    Status status{};
    update(ProjectChangePhase::Write, 0);
    for (; i < changes.size(); ++i) {
        if (stop.stop_requested()) {
            status = fail("Replacement cancelled");
            break;
        }
        const auto& change = changes[i];
        if (write(i)) {
            if (!change.creating(direction))
                status = offline.prepare(change.path, change.source(direction));
            if (status) status = apply(change, direction);
            if (!status) {
                status.error() += " / " + change.path.filename().string();
                break;
            }
        }
        update(ProjectChangePhase::Write, i + 1);
    }
    if (status && !drafts.empty())
        status = stop.stop_requested() ? Status{fail("Replacement cancelled")} : Access::saveDrafts(drafts);
    if (!status && i) {
        const auto written = i;
        if (progress) progress(context, ProjectChangePhase::Rollback, 0, written);
        const auto reverse = direction == ProjectChangeDirection::Replace ?
            ProjectChangeDirection::Undo : ProjectChangeDirection::Replace;
        while (i) {
            const auto& change = changes[--i];
            if (write(i) && !apply(change, reverse))
                status.error() += " / Cannot roll back " + change.path.filename().string();
            if (progress) progress(context, ProjectChangePhase::Rollback, written - i, written);
        }
    }
    if (status) offline.commit();
    return status;
}

Alpha::Engine::Result<std::string> exportAsset(ProjectFiles::Export save) {
    Vcs::OfflineEdits edits;
    auto result = save([&](const auto& path, std::string_view before) { return edits.prepare(path, before); });
    if (result) edits.commit();
    return result;
}
}

const ProjectFiles& workspaceFiles() {
    using Source = Vcs::OfflineEdits;
    static constexpr ProjectFiles files{Source::read, Source::write, Source::access, Source::active,
                                        Source::drafted, commitWorkspace, exportAsset,
                                        Source::draftCount, Source::takeNotice};
    return files;
}
} // namespace Editor
