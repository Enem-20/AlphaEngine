#pragma once
#include "RevisionJob.hpp"
#include "OfflineEdits.hpp"

namespace Editor::Vcs {
// An explicit Check out button already identifies the file. Keep the current
// tool and its drafts alive while the worker verifies the server reply.
class DirectCheckout {
    RevisionJob job_;
    std::string name_;
  public:
    bool running() const { return job_.running(); }
    Status start(const std::filesystem::path& root, const std::filesystem::path& path) {
        if (running()) return Alpha::Engine::fail("Wait for the current checkout");
        const auto relative = path.lexically_relative(root);
        if (relative.empty() || *relative.begin() == ".." || relative.lexically_normal() != relative ||
            !OfflineEdits::bound(root))
            return Alpha::Engine::fail("Check the Perforce workspace in Version Control > Setup");
        const auto bytes = relative.generic_u8string();
        name_.assign(bytes.begin(), bytes.end());
        job_.submit(root, {.kind = Request::Kind::Files, .provider = Provider::Perforce,
            .selected = {{name_}}, .operation = FileAction::Checkout, .quick = true});
        return {};
    }
    void poll(auto&& report) {
        if (auto result = job_.take()) {
            if (result->error.empty() && !result->warning.empty())
                report(Status{Alpha::Engine::fail(result->warning)}, "");
            else if (result->error.empty()) report(Status{}, "Checked out " + name_);
            else {
                OfflineEdits::invalidate(revisionPath(name_));
                report(Status{Alpha::Engine::fail("Checkout not confirmed: " + name_ + " / " + result->error)}, "");
            }
        }
    }
};
} // namespace Editor::Vcs
