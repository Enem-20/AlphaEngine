#pragma once

#include "LspServers.hpp"

namespace Editor {
struct PlaySources {
    static bool accepts(const std::filesystem::path& root, const std::filesystem::path& path) {
        const auto relative = path.lexically_normal().lexically_relative(root).generic_u8string();
        if (relative.starts_with(u8"assets/ui/"))
            return relative.ends_with(u8".ui.json") || relative.ends_with(u8".style.json");
        if (relative.starts_with(u8"src/ui/") && relative.ends_with(u8".json")) return true;
        if (!relative.starts_with(u8"src/") && !relative.starts_with(u8"include/")) return false;
        const auto language = lspLanguage(path);
        return language == LspLanguage::Cpp || language == LspLanguage::Lua;
    }
};
}
