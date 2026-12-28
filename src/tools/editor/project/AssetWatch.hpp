#pragma once
#include "../core/FileStamp.hpp"
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <vector>

namespace Editor {
class AssetWatch {
    using Clock = std::chrono::steady_clock;
    using Path = std::filesystem::path;
    struct Directory {
        Path path;
        std::filesystem::file_time_type time;
    };
    std::vector<Directory> dirs_;
    Clock::time_point next_{};
    std::size_t cursor_{};
    bool retry_{};

    static auto stamp(const Path& path) {
        std::error_code error;
        return fileStamp(path, error);
    }
public:
    void reset() {
        dirs_.clear();
        cursor_ = 0;
        retry_ = false;
        next_ = Clock::now() + std::chrono::milliseconds(600);
    }
    void track(const Path& directory) {
        dirs_.push_back({directory, stamp(directory)});
    }
    void retry() {
        retry_ = true;
        next_ = Clock::now() + std::chrono::seconds(3);
    }
    bool changed(Clock::time_point now = Clock::now()) {
        if (now < next_) return false;
        if (retry_) return true;
        next_ = now + std::chrono::milliseconds(600);
        const auto end = std::min(dirs_.size(), cursor_ + 64);
        for (; cursor_ < end; ++cursor_) {
            const auto& dir = dirs_[cursor_];
            if (dir.time != stamp(dir.path)) return true;
        }
        if (cursor_ == dirs_.size()) cursor_ = 0;
        else next_ = now + std::chrono::milliseconds(20);
        return false;
    }
};
}
