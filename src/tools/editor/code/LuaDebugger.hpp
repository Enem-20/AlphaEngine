#pragma once

#include "NativeDebugger.hpp"
#include <Alpha/Contracts/LuaDebug.hpp>
#include <map>
#include <set>

namespace Editor {
class LuaDebugger {
  public:
    using Breakpoint = NativeDebugger::Breakpoint;
    using Frame = NativeDebugger::Frame;
    using Variable = NativeDebugger::Variable;

  private:
    using Path = Alpha::LuaDebug::Path;
    using Id = Alpha::LuaDebug::Id;
    using Clock = std::chrono::steady_clock;
    using Status = Alpha::Engine::Status;
    Path folder_, root_;
    std::map<Id, Path> sources_;
    std::vector<Frame> frames_;
    std::vector<std::vector<Variable>> locals_;
    int selected_{};
    unsigned revision_{};
    Id stop_{};
    std::string status_;
    Clock::time_point refresh_{}, heartbeat_{};

    void index(const Path& path) {
        if (path.extension() != ".lua") return;
        std::error_code ec;
        if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(path, ec))) return;
        std::ifstream file(path, std::ios::binary);
        if (!file) return;
        const std::string bytes(std::istreambuf_iterator<char>(file), {});
        sources_.try_emplace(Alpha::LuaDebug::key(bytes), path);
        for (const auto& base : {root_, root_ / "src/scripts/lua", root_ / "assets"}) {
            const auto name = path.lexically_relative(base);
            if (name.empty() || *name.begin() == "..") continue;
            const auto text = name.generic_u8string();
            sources_.try_emplace(Alpha::LuaDebug::key({reinterpret_cast<const char*>(text.data()), text.size()}), path);
        }
    }
    void command(std::string_view action) {
        if (!paused()) return;
        if (!Alpha::LuaDebug::publish(folder_ / "command", [&](auto& out) { out << stop_ << ' ' << action; })) {
            status_ = "Cannot resume Lua";
            return;
        }
        frames_.clear();
        locals_.clear();
        selected_ = 0;
        status_ = "Lua running";
    }

  public:
    LuaDebugger() = default;
    LuaDebugger(const LuaDebugger&) = delete;
    LuaDebugger& operator=(const LuaDebugger&) = delete;
    ~LuaDebugger() { stop(); }

    Status start(const Path& root, const Path& session, std::span<const Breakpoint> points = {}) {
        namespace fs = std::filesystem;
        stop();
        std::error_code ec;
        if (!session.is_absolute() || !fs::is_directory(fs::symlink_status(session, ec)) ||
            !fs::is_empty(session, ec) || ec) return Alpha::Engine::fail("Expected an empty Lua debug directory");
        root_ = fs::absolute(root, ec).lexically_normal();
        if (ec || !fs::is_directory(root_, ec)) return Alpha::Engine::fail("Missing Lua project root");
        folder_ = session;
        for (const auto& dir : {root_ / "src", root_ / "assets"}) {
            if (!fs::is_directory(fs::symlink_status(dir, ec))) continue;
            for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end;
                 !ec && it != end; it.increment(ec))
                index(it->path());
        }
        if (auto result = breakpoints(points); !result) {
            stop();
            return result;
        }
        if (!Alpha::LuaDebug::publish(folder_ / "owner", [](auto& out) { out << 1; })) {
            stop();
            return Alpha::Engine::fail("Cannot create Lua debugger heartbeat");
        }
        status_ = "Lua running";
        return {};
    }
    Status breakpoints(std::span<const Breakpoint> points) {
        if (!active()) return Alpha::Engine::fail("Lua debugger is stopped");
        std::map<Path, std::set<int>> byFile;
        for (const auto& point : points) {
            if (point.line < 1 || point.file.extension() != ".lua") continue;
            const auto file = (root_ / point.file).lexically_normal();
            const auto relative = file.lexically_relative(root_);
            if (relative.empty() || *relative.begin() == "..") continue;
            byFile[file].insert(point.line);
        }
        for (const auto& [path, lines] : byFile) index(path);
        if (!Alpha::LuaDebug::publish(folder_ / "points", [&](auto& out) {
            for (const auto& [id, file] : sources_) {
                auto found = byFile.find(file);
                if (found == byFile.end()) out << id << " 0\n";
                else for (int line : found->second) out << id << ' ' << line << '\n';
            }
        })) return Alpha::Engine::fail("Cannot update Lua breakpoints");
        return {};
    }
    void poll() {
        namespace fs = std::filesystem;
        auto now = Clock::now();
        if (!active() || now < refresh_) return;
        refresh_ = now + std::chrono::milliseconds(12);
        if (now >= heartbeat_) {
            std::error_code ec;
            fs::last_write_time(folder_ / "owner", fs::file_time_type::clock::now(), ec);
            if (ec) {
                stop();
                status_ = "Lost Lua debug session";
                return;
            }
            heartbeat_ = now + std::chrono::seconds(1);
        }
        std::ifstream input(folder_ / "state", std::ios::binary);
        Id token{};
        unsigned count{};
        if (!(input >> token >> count) || token == stop_ || !count || count > 64) return;
        std::vector<Frame> frames;
        std::vector<std::vector<Variable>> locals(count);
        for (unsigned i = 0; i < count; ++i) {
            Id id{};
            unsigned size{};
            auto& frame = frames.emplace_back();
            frame.level = int(i);
            if (!(input >> id >> frame.line >> std::quoted(frame.function) >> size) || size > 96) return;
            if (auto found = sources_.find(id); found != sources_.end()) frame.file = found->second;
            locals[i].resize(size);
            for (auto& var : locals[i])
                if (!(input >> std::quoted(var.name) >> std::quoted(var.value))) return;
        }
        frames_.swap(frames);
        locals_.swap(locals);
        selected_ = 0;
        stop_ = token;
        ++revision_;
        status_ = "Lua paused";
    }
    void stop() {
        if (!active()) return;
        std::error_code ec;
        for (auto file : {"owner", "pause", "command", "state", "points", "stopped"})
            std::filesystem::remove(folder_ / file, ec);
        folder_.clear();
        sources_.clear();
        frames_.clear();
        locals_.clear();
        heartbeat_ = refresh_ = {};
        selected_ = 0;
        stop_ = 0;
        status_ = "Lua stopped";
    }
    void pause() {
        if (!running()) return;
        status_ = Alpha::LuaDebug::publish(folder_ / "pause", [](auto& out) { out << 1; })
            ? "Waiting for Lua" : "Cannot pause Lua";
    }
    void resume() { command("resume"); }
    void stepIn() { command("in"); }
    void stepOver() { command("over"); }
    void stepOut() { command("out"); }
    void selectFrame(int level) {
        if (level >= 0 && level < int(frames_.size())) selected_ = level;
    }
    bool active() const { return !folder_.empty(); }
    bool paused() const { return !frames_.empty(); }
    bool running() const { return active() && !paused(); }
    int selectedFrame() const { return selected_; }
    unsigned stopRevision() const { return revision_; }
    const std::vector<Frame>& frames() const { return frames_; }
    const std::vector<Variable>& locals() const {
        static const std::vector<Variable> empty;
        return paused() ? locals_[selected_] : empty;
    }
    const std::string& status() const { return status_; }
    std::string takeOutput() { return {}; }
};
}
