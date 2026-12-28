#pragma once
#include "ProjectTreeModel.hpp"
#include <span>

namespace Editor {
struct FileMoves {
    using Path = ProjectTreeModel::Path;
    using Entry = std::pair<Path, Path>;
    using Batch = std::span<const Entry>;

    static Path destination(Batch moves, const Path& path) {
        for (const auto& [from, to] : moves) {
            if (from == path) return to;
            auto part = path.lexically_relative(from);
            if (!part.empty() && *part.begin() != "..") return to / part;
        }
        return path;
    }

    static Status apply(ProjectTreeModel& model, Batch moves, auto&& finish) {
        std::size_t done{};
        Status status;
        for (const auto& [from, to] : moves) {
            if (auto leaf = ProjectTreeModel::entryName(to.filename().generic_string()); !leaf) {
                status = fail(leaf.error());
                break;
            }
            status = model.transfer(from, to);
            if (!status) break;
            ++done;
        }
        if (status) status = finish();
        if (!status) {
            while (done) {
                const auto& [from, to] = moves[--done];
                if (auto undo = model.transfer(to, from); !undo)
                    status.error() += " / Cannot restore " + from.filename().string() + ": " + undo.error();
            }
        }
        return status;
    }
    static Status apply(ProjectTreeModel& model, Batch moves) {
        return apply(model, moves, []() -> Status { return {}; });
    }
};
}
