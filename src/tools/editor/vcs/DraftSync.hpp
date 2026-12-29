#pragma once

#include "OfflineEdits.hpp"

namespace Editor::Vcs {
// Run on the existing access worker. Every attempt starts with a fresh
// mapping, ownership, lock and revision check, including after a lost reply.
struct DraftSync {
    std::filesystem::path root;

    Result<std::vector<SaveCheckout>> sync(auto& repo, std::span<const std::string> paths,
                                           std::stop_token stop) const {
        auto state = repo.editAccess(paths);
        if (!state || stop.stop_requested() || !OfflineEdits::draftCount()) return state;
        OfflineEdits::CheckoutBatch claims(stop);
        std::vector<Change> files;
        std::vector<std::string> names;
        for (auto& file : *state) {
            if (file.state != SaveState::Blocked || file.reason != AccessReason::Checkout) continue;
            auto base = claims.draft(file.path);
            if (!base) continue;
            if (!base->matches()) {
                file.reason = AccessReason::Pending;
                file.message = "Working file changed. Compare both versions in Drafts.";
                continue;
            }
            files.push_back({file.path});
            names.push_back(file.path);
        }
        if (files.empty() || stop.stop_requested() || !OfflineEdits::sameWorkspace(root)) return state;

        // Checkout::Edit includes a confirming fstat for every member.
        // A failed batch may still have succeeded for a subset of files.
        auto status = repo.checkout(files, Checkout::Edit);
        if (stop.stop_requested()) return state;
        if (status) {
            for (auto& file : *state)
                if (std::ranges::contains(names, file.path))
                    file = {.path=file.path, .state=SaveState::Open, .exclusive=file.exclusive};
            return state;
        }
        auto actual = repo.editAccess(names);
        for (auto& file : *state) {
            if (!std::ranges::contains(names, file.path)) continue;
            if (actual) {
                auto it = std::ranges::find(*actual, file.path, &SaveCheckout::path);
                if (it != actual->end()) {
                    file = std::move(*it);
                    if (file.reason == AccessReason::Checkout)
                        file.message = "Automatic checkout failed. " + status.error();
                    continue;
                }
            }
            file.state = SaveState::Offline;
            file.reason = AccessReason::None;
            file.message = "Checkout unconfirmed. Will check again. " + status.error();
        }
        return state;
    }

    auto operator()(const std::vector<std::string>& paths, std::stop_token stop) const {
        Repository repo(root, Provider::Perforce, stop);
        return sync(repo, paths, stop);
    }
};
} // namespace Editor::Vcs
