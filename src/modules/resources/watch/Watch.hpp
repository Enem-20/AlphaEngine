#pragma once

#include <chrono>
#include <filesystem>
#ifdef __APPLE__
#  include <vector>
#endif

namespace Alpha::Engine::detail {

class ResourceWatch {
public:
    explicit ResourceWatch(const std::filesystem::path& root, bool recursive = true) noexcept
        : root_(root), recursive_(recursive) { connect(); }
    ~ResourceWatch() { stop(); }
    ResourceWatch(const ResourceWatch&) = delete;
    ResourceWatch& operator=(const ResourceWatch&) = delete;

    [[nodiscard]] bool changed() noexcept {
        if (retry_ != Clock::time_point{}) {
            if (Clock::now() >= retry_) connect();
            return true;
        }
        const auto event = poll();
        if (event == Change::Rebuild) {
            stop();
            connect();
        }
        return event != Change::None;
    }

private:
    using Clock = std::chrono::steady_clock;
    enum class Change { None, Files, Rebuild };

    void connect() noexcept {
        if (start()) retry_ = {};
        else {
            stop();
            retry_ = Clock::now() + std::chrono::seconds(1);
        }
    }
    bool start() noexcept;
    Change poll() noexcept;
    void stop() noexcept;

    std::filesystem::path root_;
    Clock::time_point retry_{};
    bool recursive_;
#ifdef _WIN32
    struct Requests;
    Requests* requests_{};
#else
    int fd_ = -1;
#  ifdef __APPLE__
    std::vector<int> files_;
#  endif
#endif
};

}
