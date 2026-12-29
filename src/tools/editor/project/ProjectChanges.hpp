#pragma once

#include "SearchPattern.hpp"
#include "../vcs/OfflineEdits.hpp"
#include <Alpha/Engine/SaveFile.hpp>
#include <filesystem>
#include <span>
#include <vector>

namespace Editor {
enum class ProjectChangeDirection { Replace, Undo };
enum class ProjectChangePhase { Verify, Write, Rollback };

struct ProjectChange {
    std::filesystem::path path;
    std::string before, after;
    bool draft{};
    std::size_t count{};
    SearchSpan first{};
    std::string preview;
    enum class Kind { Edit, Create, Remove };
    Kind kind{Kind::Edit};

    bool creating(ProjectChangeDirection direction) const {
        return kind == (direction == ProjectChangeDirection::Replace ? Kind::Create : Kind::Remove);
    }

    const std::string& source(ProjectChangeDirection direction) const {
        return direction == ProjectChangeDirection::Replace ? before : after;
    }
    const std::string& target(ProjectChangeDirection direction) const {
        return direction == ProjectChangeDirection::Replace ? after : before;
    }
};

struct ProjectChanges {
    using Path = std::filesystem::path;
    static bool inside(const Path& root, const Path& path) {
        const auto relative = path.lexically_relative(root);
        std::error_code error;
        return !relative.empty() && *relative.begin() != ".." && std::filesystem::canonical(path, error) == path &&
               !error && std::filesystem::is_regular_file(path, error) && !error;
    }
    static auto normalized(std::string_view bytes) {
        if (bytes.starts_with("\xef\xbb\xbf")) bytes.remove_prefix(3);
        std::string result(bytes);
        std::erase(result, '\r');
        return result;
    }
    struct FileText {
        std::string_view original;
        std::size_t raw{}, position{};
        bool crlf{}, hasCR{};
        explicit FileText(std::string_view bytes)
            : original(bytes), raw(bytes.starts_with("\xef\xbb\xbf") ? 3 : 0), crlf(bytes.contains("\r\n")),
              hasCR(bytes.contains('\r')) {}
        std::size_t seek(std::size_t offset) {
            if (offset > position) {
                if (!hasCR) {
                    raw += offset - position;
                    position = offset;
                } else {
                    while (position < offset && raw < original.size())
                        if (original[raw++] != '\r') ++position;
                }
            }
            return raw;
        }
        void append(std::string& out, std::string_view replacement) const {
            if (!crlf) out += replacement;
            else for (char c : replacement) {
                if (c == '\n') out += '\r';
                out += c;
            }
        }
    };

    using Progress = void (*)(void*, ProjectChangePhase, std::size_t, std::size_t);

    static Alpha::Engine::Status commit(const Path& root, std::span<const ProjectChange> changes,
                                         ProjectChangeDirection direction = ProjectChangeDirection::Replace,
                                         std::stop_token stop = {}, Progress progress = nullptr, void* context = nullptr) {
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
            if (!inside(root, change.path)) return false;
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
};
}
