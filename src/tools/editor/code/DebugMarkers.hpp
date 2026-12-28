#pragma once

#include "DebugTypes.hpp"
#include <array>
#include <chrono>
#include <map>
#include <set>
#include <utility>
#include <vector>

namespace Editor {
struct DebugSources {
    static bool native(const std::filesystem::path& ext) {
        return ext == ".cpp" || ext == ".hpp" || ext == ".h" || ext == ".c" ||
               ext == ".cc" || ext == ".cxx" || ext == ".inl";
    }
    static bool lua(const std::filesystem::path& ext) { return ext == ".lua"; }
    static constexpr std::array formats{native, lua};
};

struct DebugMarkers {
    using Path = std::filesystem::path;
    std::map<Path, std::set<int>> points;
    Path current;
    int line{};
    bool changed{};

    static bool supports(const Path& file) {
        const auto ext = file.extension();
        for (auto accepts : DebugSources::formats)
            if (accepts(ext)) return true;
        return false;
    }
    void toggle(const Path& path, int number) {
        if (number < 1 || !supports(path)) return;
        auto& set = points[path];
        if (!set.erase(number)) set.insert(number);
        if (set.empty()) points.erase(path);
        changed = true;
    }
    void clearLocation() {
        current.clear();
        line = 0;
    }
};

template<auto Accepts>
class DebugBreakpointGroup {
    std::vector<DebugBreakpoint> points_;
    bool retry_{};

  public:
    const auto& points() const { return points_; }
    void invalidate() { retry_ = true; }
    bool collect(const DebugMarkers& markers) {
        std::size_t index = 0;
        bool changed = std::exchange(retry_, false);
        for (const auto& [path, lines] : markers.points) {
            if (!Accepts(path.extension())) continue;
            for (int line : lines) {
                if (index == points_.size()) {
                    points_.push_back({path, line});
                    changed = true;
                } else if (points_[index].line != line || points_[index].file != path) {
                    points_[index] = {path, line};
                    changed = true;
                }
                ++index;
            }
        }
        if (index == points_.size()) return changed;
        points_.resize(index);
        return true;
    }
};

class DebugBreakpoints {
    using Clock = std::chrono::steady_clock;
    DebugBreakpointGroup<DebugSources::native> native_;
    DebugBreakpointGroup<DebugSources::lua> lua_;
    Clock::time_point retry_{};

  public:
    const auto& native() const { return native_.points(); }
    const auto& lua() const { return lua_.points(); }
    void prepare(DebugMarkers& markers) {
        retry_ = {};
        native_.collect(markers);
        lua_.collect(markers);
        markers.changed = false;
    }
    void synchronize(DebugMarkers& markers, auto& native, auto& lua, std::string& warning) {
        if (!markers.changed && (retry_ == Clock::time_point{} || Clock::now() < retry_)) return;
        markers.changed = false;
        retry_ = {};
        warning.clear();
        auto update = [&](auto& group, auto& debugger) {
            if (!group.collect(markers)) return;
            if (auto result = debugger.breakpoints(group.points()); !result) {
                group.invalidate();
                retry_ = Clock::now() + std::chrono::milliseconds(250);
                warning = result.error();
            }
        };
        update(native_, native);
        update(lua_, lua);
    }
    auto beforeLaunch(DebugMarkers& markers, auto& lua) {
        using Result = decltype(lua.breakpoints(lua_.points()));
        if (!std::exchange(markers.changed, false)) return Result{};
        native_.collect(markers);
        if (lua_.collect(markers)) return lua.breakpoints(lua_.points());
        return Result{};
    }
};
}
