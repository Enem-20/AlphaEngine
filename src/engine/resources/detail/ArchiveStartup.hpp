#pragma once

#include <Alpha/Engine/detail/DiscReadWindow.hpp>
#include <Alpha/Engine/detail/GameArenas.hpp>

namespace Alpha::Engine::detail {
class DiscDirectory {
    DiscReadWindow* pending_{};

public:
    DiscDirectory() = default;
    DiscDirectory(const DiscDirectory&) = delete;
    DiscDirectory& operator=(const DiscDirectory&) = delete;

    static DiscReadWindow* allocate(unsigned bytes) {
        auto* data = resourceArena().allocate(sizeof(DiscReadWindow));
        return data ? new (data) DiscReadWindow(bytes / DiscReadWindow::sectorBytes) : nullptr;
    }

    bool begin(unsigned bytes, auto submit) {
        if (pending_) return false;
        auto* window = allocate(bytes);
        if (!window) return false;
        if (!window->beginDirectory(submit)) {
            resourceArena().release(window);
            return false;
        }
        pending_ = window;
        return true;
    }

    DiscReadWindow* finish(bool use, auto wait) {
        auto* window = pending_;
        if (!window) return nullptr;
        pending_ = nullptr;
        if (wait() && use) {
            window->directoryReady();
            return window;
        }
        resourceArena().release(window);
        return nullptr;
    }
};

template<class Scenes, class... Systems>
consteval bool needsBufferedArchive() {
    auto usesArchive = []<class System> {
        if constexpr (requires { Scenes::startupContains(System::bufferedArchiveFor); })
            return Scenes::startupContains(System::bufferedArchiveFor);
        else return false;
    };
    return (usesArchive.template operator()<Systems>() || ...);
}

class ArchiveStartup {
    bool pending_;

public:
    explicit ArchiveStartup(bool enabled) noexcept;
    ArchiveStartup(const ArchiveStartup&) = delete;
    ArchiveStartup& operator=(const ArchiveStartup&) = delete;
    ~ArchiveStartup();
};
}
