#pragma once
#include <filesystem>
#include <vector>

namespace Editor::Vcs {
enum class FileAction {
    None, Compare, Checkout, Lock, Unlock, Exclusive, Reconcile, Unopen, Revert, DefaultList, IgnoredAdds, Review, Drafts
};
struct FileIntent {
    FileAction action{};
    std::vector<std::filesystem::path> paths;
};
} // namespace Editor::Vcs
