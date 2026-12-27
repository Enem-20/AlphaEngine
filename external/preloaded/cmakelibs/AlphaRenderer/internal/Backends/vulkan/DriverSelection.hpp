#pragma once

#include <string>
#if defined(__linux__) && !defined(__ANDROID__)
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string_view>
#endif

namespace Alpha::Engine::Render::vulkan {

#if defined(__linux__) && !defined(__ANDROID__)
namespace fs = std::filesystem;

inline constexpr const char* selectionVariables[]{
    "VK_DRIVER_FILES", "VK_ICD_FILENAMES", "VK_ADD_DRIVER_FILES",
    "VK_LOADER_DRIVERS_SELECT", "VK_LOADER_DRIVERS_DISABLE", "VK_LOADER_DRIVERS_FORCE",
    "DRI_PRIME", "MESA_VK_DEVICE_SELECT", "__VK_LAYER_NV_optimus", "__NV_PRIME_RENDER_OFFLOAD",
    "VK_INSTANCE_LAYERS", "VK_LOADER_LAYERS_ENABLE", "SDL_VULKAN_LIBRARY"
};

inline bool explicitSelection() {
    for (auto name : selectionVariables)
        if (std::getenv(name)) return true;
    return false;
}

inline std::string displayDriver(const fs::path& drm) {
    std::error_code ec;
    fs::path active;
    for (fs::directory_iterator it(drm, ec), end; !ec && it != end; it.increment(ec)) {
        const auto name = it->path().filename().string();
        if (!name.starts_with("card")) continue;
        const auto dash = name.find_first_not_of("0123456789", 4);
        if (dash == name.npos || dash == 4 || name[dash] != '-') continue;
        std::string state;
        if (!(std::ifstream(it->path() / "enabled") >> state)) return {};
        if (state != "enabled") continue;
        const auto card = drm / name.substr(0, dash);
        if (!active.empty() && card != active) return {};
        active = card;
    }
    if (ec || active.empty()) return {};
    const auto driver = fs::read_symlink(active / "device/driver", ec).filename().string();
    if (ec || driver.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != driver.npos)
        return {};
    return driver;
}

inline std::string manifest(std::initializer_list<fs::path> directories, std::string_view driver) {
    if (driver.empty()) return {};
    const auto prefix = std::string(driver) + "_icd.";
    std::error_code ec;
    std::string match;
    for (const auto& directory : directories) {
        for (fs::directory_iterator it(directory, ec), end; !ec && it != end; it.increment(ec)) {
            const auto name = it->path().filename().string();
            if (!name.starts_with(prefix) || !name.ends_with(".json") || name.contains(':')) continue;
            if (!match.empty() || !it->is_regular_file(ec)) return {};
            match = it->path().string();
        }
        if (ec && ec != std::errc::no_such_file_or_directory) return {};
    }
    return match;
}

inline std::string preferred() {
    return manifest({"/etc/vulkan/icd.d", "/usr/local/share/vulkan/icd.d", "/usr/share/vulkan/icd.d"},
                    displayDriver("/sys/class/drm"));
}

class ManifestOverride {
    bool applied_{};
public:
    explicit ManifestOverride(const std::string& file) {
        applied_ = !file.empty() && ::setenv("VK_DRIVER_FILES", file.c_str(), 0) == 0;
    }
    ManifestOverride(const ManifestOverride&) = delete;
    ManifestOverride& operator=(const ManifestOverride&) = delete;
    ~ManifestOverride() {
        if (applied_) ::unsetenv("VK_DRIVER_FILES");
    }
    bool applied() const { return applied_; }
};
#else
inline std::string preferred() { return {}; }
#endif

class DriverSelection {
#if defined(__linux__) && !defined(__ANDROID__)
    inline static std::mutex mutex_;
#endif
    using Discover = std::string (*)();
    Discover discover_;
    bool filtered_{};
public:
    explicit DriverSelection(Discover discover) : discover_(discover) {}

    auto load(auto&& create) {
#if defined(__linux__) && !defined(__ANDROID__)
        std::lock_guard lock(mutex_);
        if (discover_ && !explicitSelection()) {
            ManifestOverride selection(discover_());
            filtered_ = selection.applied();
            return create();
        }
#endif
        return create();
    }

    static auto open(auto&& launch, Discover discover = preferred) {
        DriverSelection first(discover);
        auto status = launch(first);
        if (!status && first.filtered_) {
            DriverSelection fallback(nullptr);
            return launch(fallback);
        }
        return status;
    }
};

}
