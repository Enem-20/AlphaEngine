#pragma once

#include <filesystem>

namespace Alpha::Engine::detail {

template<bool IncludeFiles, class Subscribe>
bool watchTree(const std::filesystem::path& root, bool recursive, Subscribe subscribe) noexcept {
    namespace fs = std::filesystem;
    if (!subscribe(root, true)) return false;
    if (!recursive && !IncludeFiles) return true;
    std::error_code error;
    for (fs::recursive_directory_iterator it(root, error), end; !error && it != end; it.increment(error)) {
        if (!recursive) it.disable_recursion_pending();
        const auto status = it->symlink_status(error);
        if (error) return false;
        const bool directory = fs::is_directory(status);
        if ((directory && recursive) || (IncludeFiles && fs::is_regular_file(status)))
            if (!subscribe(it->path(), directory)) return false;
    }
    return !error;
}

}
