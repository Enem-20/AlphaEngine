#pragma once

#if !ALPHA_PS1
#include <Alpha/Contracts/LuaDebug.hpp>
#include <charconv>
#include <cstdlib>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

extern "C" {
#include <lua.h>
#include <luajit.h>
}

namespace Alpha::LuaDebug {
class DebugHook {
    struct Frame {
        Id source;
        int line;
        std::string name;
        std::vector<std::pair<std::string, std::string>> locals;
    };
    using Clock = std::chrono::steady_clock;
    Path folder_;
    std::mutex gate_;
    std::map<Id, std::set<int>> points_;
    Clock::time_point next_{};
    std::filesystem::file_time_type stamp_{};
    bool pause_{};
    lua_State* stepping_{};
    int level_{};

    static Id source(std::string_view name) {
        if (name.starts_with("@alpha:")) {
            Id id{};
            std::from_chars(name.data() + 7, name.data() + name.size(), id);
            return id;
        }
        if (!name.starts_with('@')) return 0;
        name.remove_prefix(1);
        if (name.starts_with("./")) name.remove_prefix(2);
        return key(name);
    }
    static std::string value(lua_State* vm) {
        switch (lua_type(vm, -1)) {
        case LUA_TBOOLEAN: return lua_toboolean(vm, -1) ? "true" : "false";
        case LUA_TNUMBER: {
            char buffer[64];
            auto result = std::to_chars(buffer, buffer + sizeof(buffer), lua_tonumber(vm, -1));
            return std::string(buffer, result.ptr);
        }
        case LUA_TSTRING: {
            std::size_t size{};
            auto text = lua_tolstring(vm, -1, &size);
            std::string output = "\"";
            for (std::size_t i = 0; i < size && i < 256; ++i)
                output += static_cast<unsigned char>(text[i]) < 32 ? ' ' : text[i];
            return output + (size > 256 ? "...\"" : "\"");
        }
        default: return lua_typename(vm, lua_type(vm, -1));
        }
    }
    static int depth(lua_State* vm) {
        lua_Debug frame{};
        int count{};
        while (count < 512 && lua_getstack(vm, count, &frame)) ++count;
        return count;
    }
    std::vector<Frame> stack(lua_State* vm) const {
        std::vector<Frame> frames;
        lua_Debug record{};
        for (int i = 0; i < 64 && lua_getstack(vm, i, &record); ++i) {
            if (!lua_getinfo(vm, "nSl", &record) || !record.source || record.currentline < 1) continue;
            const Id id = source(record.source);
            if (!points_.contains(id)) continue;
            auto& frame = frames.emplace_back(id, record.currentline, record.name ? record.name : "<chunk>");
            if (!lua_checkstack(vm, 1)) continue;
            for (int slot = 1; slot <= 96; ++slot) {
                const char* name = lua_getlocal(vm, &record, slot);
                if (!name) break;
                if (*name != '(') frame.locals.emplace_back(name, value(vm));
                lua_pop(vm, 1);
            }
        }
        return frames;
    }
    void refresh() {
        const auto now = Clock::now();
        if (now < next_) return;
        next_ = now + std::chrono::milliseconds(35);
        if (!live(folder_)) {
            points_.clear();
            stepping_ = nullptr;
            stamp_ = {};
            return;
        }
        std::error_code ec;
        pause_ = std::filesystem::exists(folder_ / "pause", ec);
        const auto file = folder_ / "points";
        const auto stamp = std::filesystem::last_write_time(file, ec);
        if (ec || stamp == stamp_) return;
        std::ifstream input(file, std::ios::binary);
        if (!input) return;
        std::map<Id, std::set<int>> next;
        Id id;
        int line;
        while (input >> id >> line) {
            auto& entries = next[id];
            if (line > 0) entries.insert(line);
        }
        if (!input.eof()) return;
        stamp_ = stamp;
        points_.swap(next);
    }
    void wait(lua_State* vm, const std::vector<Frame>& frames) {
        const auto stop = Id(Clock::now().time_since_epoch().count());
        if (!publish(folder_ / "state", [&](auto& out) {
            out << stop << ' ' << frames.size() << '\n';
            for (const auto& frame : frames) {
                out << frame.source << ' ' << frame.line << ' ' << std::quoted(frame.name) << ' ' << frame.locals.size() << '\n';
                for (const auto& [name, value] : frame.locals)
                    out << std::quoted(name) << ' ' << std::quoted(value) << '\n';
            }
        })) return;
        std::error_code ec;
        std::filesystem::remove(folder_ / "pause", ec);
        pause_ = false;
        stepping_ = nullptr;
        while (live(folder_)) {
            std::ifstream in(folder_ / "command", std::ios::binary);
            Id token{};
            std::string command;
            if (in >> token >> command && token == stop) {
                if (command == "in" || command == "over" || command == "out") {
                    stepping_ = vm;
                    level_ = command == "in" ? 512 : depth(vm) - int(command == "out");
                }
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(12));
        }
        std::filesystem::remove(folder_ / "state", ec);
        next_ = {};
    }
    void line(lua_State* vm, lua_Debug* record) {
        std::lock_guard lock(gate_);
        refresh();
        if (points_.empty() || record->currentline <= 0 || !lua_getinfo(vm, "S", record) || !record->source) return;
        const auto found = points_.find(source(record->source));
        if (found == points_.end()) return;
        if (!pause_ && !found->second.contains(record->currentline) &&
            !(stepping_ == vm && depth(vm) <= level_)) return;
        const auto frames = stack(vm);
        if (frames.empty()) return;
        std::error_code ec;
        const auto claim = folder_ / "stopped";
        if (!std::filesystem::create_directory(claim, ec)) return;
        wait(vm, frames);
        std::filesystem::remove(claim, ec);
    }
    DebugHook() {
        const char* path = std::getenv("ALPHA_LUA_DEBUG");
        if (!path || !*path) return;
        Path dir(path);
        std::error_code ec;
        if (dir.is_absolute() && std::filesystem::is_directory(std::filesystem::symlink_status(dir, ec)) && live(dir))
            folder_ = std::move(dir);
    }
    static DebugHook& instance() {
        static DebugHook hook;
        return hook;
    }

  public:
    static bool active() { return !instance().folder_.empty(); }
    static void trace(lua_State* vm, lua_Debug* record) {
        if (record->event == LUA_HOOKLINE) instance().line(vm, record);
    }
    static void attach(lua_State* vm) {
        if (!active()) return;
        luaJIT_setmode(vm, 0, LUAJIT_MODE_ENGINE | LUAJIT_MODE_OFF);
        lua_sethook(vm, trace, LUA_MASKLINE, 0);
    }
};
}
#endif
