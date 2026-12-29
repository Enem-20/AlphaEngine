#pragma once

#include "ProjectHistory.hpp"
#include <map>
#include <set>
#include <variant>

namespace Editor::Vcs::pending {
enum class Cancel { Keep, Restore };
using Operation = std::variant<const Changelist*, Cancel, Checkout>;
// One command handles only one operation. In particular, never combine
// reconcile -a and -d: Perforce can infer a move from the two sets of files.
struct Batch {
    struct Item {
        const Change* selected;
        std::string depot, disk;
        bool exclusive{};
    };
    cli::Args paths;
    std::map<std::string, Item, std::less<>> items;
    std::size_t bytes{};
    static constexpr std::size_t limit = 16384; // Leave space for global flags on Windows.

    cli::Args arguments(cli::Args command) const {
        command.insert(command.end(), paths.begin(), paths.end());
        return command;
    }
};

struct Plan {
    std::map<cli::Args, std::vector<Batch>> groups;
    std::set<std::string> sources;
    std::map<std::string, std::string> expected;

    // The caller keeps the selected changes alive throughout the operation.
    static Result<Plan> make(const std::filesystem::path& root, Operation operation, std::span<const Change> selected) {
        using cli::fail;
        if (selected.empty()) return fail("Select files to update");
        const auto* destination = std::get_if<const Changelist*>(&operation);
        const auto* target = destination ? *destination : nullptr;
        const auto* checkout = std::get_if<Checkout>(&operation);
        const auto* cancel = std::get_if<Cancel>(&operation);
        Plan plan;
        if (target && target->id != "default") {
            if (!project::number(target->id) || target->stamp.empty() || target->submitted || target->shelved ||
                target->paths.size() != target->actions.size())
                return fail("Review an unshelved pending changelist first");
            for (std::size_t i = 0; i < target->paths.size(); ++i)
                if (!plan.expected.emplace(target->paths[i], target->actions[i]).second)
                    return fail("Ambiguous changelist mapping");
        }
        std::set<std::string_view> seen;
        for (const auto& file : selected) {
            const auto& path = file.path;
            if (!cli::safe(root, path) || path.contains("...") || path.find_first_of("\r\n\t") != path.npos)
                return fail("Unsafe project path");
            if (!seen.emplace(path).second) return fail("Duplicate file in selection");
            if (file.staged == file.changelist.empty() || (file.numbered() && !project::number(file.changelist)))
                return fail("Refresh Perforce status for " + path);
            if (target && file.changelist == target->id) {
                if (file.numbered() && (!plan.expected.contains(path) || plan.expected.at(path) != file.status))
                    return fail("Changelist changed. Review " + path);
                continue;
            }
            if ((!file.simpleAction() && !(checkout && !file.staged && file.status.empty())) ||
                !file.from.empty() || (cancel && !file.staged))
                return fail("Select only simple add, edit or delete actions. Check " + path);
            if (file.numbered()) plan.sources.insert(file.changelist);
            if (target && target->id != "default" && !plan.expected.emplace(path, file.status).second)
                return fail("File already in target changelist. Refresh " + path);
            cli::Args command;
            if (cancel) {
                // An add has no depot contents to restore. Never remove it from disk.
                if (*cancel == Cancel::Keep || file.status == "add")
                    command = {"revert", "-k", "-c", file.changelist};
                else {
                    if (file.stamp.empty()) return fail("Refresh before restoring " + path);
                    command = {"revert", "-c", file.changelist};
                }
            } else if (checkout) {
                if (!file.staged) {
                    if ((!file.status.empty() && file.status != "edit") || *checkout == Checkout::UnlockSubmit)
                        return fail("Checkout requires a synced file. Check " + path);
                    command = {"edit"};
                    if (*checkout == Checkout::ExclusiveType) command.insert(command.end(), {"-t", "+l"});
                } else if (*checkout == Checkout::LockSubmit || *checkout == Checkout::UnlockSubmit) {
                    command = {*checkout == Checkout::LockSubmit ? "lock" : "unlock", "-c", file.changelist};
                } else if (*checkout == Checkout::ExclusiveType && file.status != "delete")
                    command = {"reopen", "-t", "+l"};
                else
                    return fail("File already open. Check " + path);
            } else if (!target)
                return fail("Choose a target changelist");
            else if (file.staged)
                command = {"reopen", "-c", target->id};
            else
                command = {"reconcile", file.status == "add" ? "-a" : file.status == "edit" ? "-e" : "-d",
                           "-c", target->id};
            auto name = cli::escape(root / pathFromUtf8(path));
            const auto size = name.size() + 4;
            if (size > Batch::limit) return fail("Perforce file path too long");
            auto& batches = plan.groups[command];
            if (batches.empty() || batches.back().bytes + size > Batch::limit) batches.emplace_back();
            auto& batch = batches.back();
            batch.paths.push_back(std::move(name));
            batch.bytes += size;
            batch.items.emplace(path, Batch::Item{&file});
        }
        return plan;
    }
    bool matches(const Changelist& result) const {
        if (result.paths.size() != expected.size() || result.paths.size() != result.actions.size()) return false;
        auto remaining = expected;
        for (std::size_t i = 0; i < result.paths.size(); ++i) {
            auto it = remaining.find(result.paths[i]);
            if (it == remaining.end() || it->second != result.actions[i]) return false;
            remaining.erase(it);
        }
        return true;
    }
};
} // namespace Editor::Vcs::pending
