#pragma once

#if !ALPHA_PS1
#include <Alpha/Contracts/IO.hpp>
#include <Alpha/Contracts/LuaDebug.hpp>
#include <algorithm>
#include <cstdlib>
#include <thread>
#include <vector>

namespace Alpha::LuaDebug {
class DebugTransport {
    using Clock = std::chrono::steady_clock;
    Path folder_;
    std::vector<Id> sources_;
    std::vector<std::pair<Id, int>> points_;
    Clock::time_point next_{};
    Id pointRevision_{};
    bool pause_{};

    std::string command(Id stop) const {
        Alpha::IO::InputFile input(folder_ / "command", Alpha::IO::binary);
        Id token{};
        std::string action;
        if (input >> token >> action && token == stop) return action;
        return {};
    }

  public:
    DebugTransport() {
#if defined(_WIN32)
        const auto* path = _wgetenv(L"ALPHA_LUA_DEBUG");
#else
        const auto* path = std::getenv("ALPHA_LUA_DEBUG");
#endif
        if (!path || !*path) return;
        Path dir(path);
        std::error_code ec;
        if (dir.is_absolute() && std::filesystem::is_directory(std::filesystem::symlink_status(dir, ec)) && live(dir))
            folder_ = std::move(dir);
    }
    bool active() const { return !folder_.empty(); }
    bool hasBreakpoints() const { return !points_.empty(); }
    bool pauseRequested() const { return pause_; }
    bool contains(Id id) const { return std::ranges::binary_search(sources_, id); }
    bool matches(Id id, int line) const {
        return std::ranges::binary_search(points_, std::pair{id, line});
    }

    void refresh() {
        const auto now = Clock::now();
        if (now < next_) return;
        next_ = now + std::chrono::milliseconds(35);
        if (!live(folder_)) {
            points_.clear();
            sources_.clear();
            pause_ = false;
            pointRevision_ = {};
            return;
        }
        std::error_code ec;
        pause_ = std::filesystem::exists(folder_ / "pause", ec);
        Alpha::IO::InputFile input(folder_ / "points", Alpha::IO::binary);
        Id revision{};
        if (!(input >> revision) || revision == pointRevision_) return;
        decltype(sources_) sources;
        decltype(points_) points;
        Id id;
        int line;
        while (input >> id >> line) {
            sources.push_back(id);
            if (line > 0) points.emplace_back(id, line);
        }
        if (!input.eof()) return;
        input.close();
        pointRevision_ = revision;
        std::ranges::sort(sources);
        std::ranges::sort(points);
        sources_.swap(sources);
        points_.swap(points);
    }

    std::string wait(const auto& frames) {
        std::error_code ec;
        const auto claim = folder_ / "stopped";
        if (!std::filesystem::create_directory(claim, ec)) return {};
        const auto stop = Id(Clock::now().time_since_epoch().count());
        if (!publish(folder_ / "state", [&](auto& out) {
            out << stop << ' ' << frames.size() << '\n';
            for (const auto& frame : frames) {
                out << frame.source << ' ' << frame.line << ' ' << Alpha::IO::quoted(frame.name) << ' ' << frame.locals.size() << '\n';
                for (const auto& [name, value] : frame.locals)
                    out << Alpha::IO::quoted(name) << ' ' << Alpha::IO::quoted(value) << '\n';
            }
        })) {
            std::filesystem::remove(claim, ec);
            return {};
        }
        std::filesystem::remove(folder_ / "pause", ec);
        pause_ = false;
        std::string action;
        while (live(folder_)) {
            action = command(stop);
            if (!action.empty()) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(12));
        }
        std::filesystem::remove(folder_ / "command", ec);
        std::filesystem::remove(folder_ / "state", ec);
        std::filesystem::remove(claim, ec);
        next_ = {};
        return action;
    }
};
}
#endif
