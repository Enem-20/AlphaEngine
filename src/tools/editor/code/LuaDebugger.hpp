#pragma once

#include <Alpha/Contracts/IO.hpp>
#include "LuaSources.hpp"
#include <Alpha/Contracts/Result.hpp>

namespace Editor {
class LuaDebugger {
  public:
    using Breakpoint = DebugBreakpoint;
    using Frame = DebugFrame;
    using Variable = DebugVariable;

  private:
    using Path = Alpha::LuaDebug::Path;
    using Id = Alpha::LuaDebug::Id;
    using Clock = std::chrono::steady_clock;
    using Status = Alpha::Engine::Status;
    Path folder_, pending_;
    LuaSourceIndex index_;
    LuaSources sources_;
    std::vector<Frame> frames_;
    std::vector<std::vector<Variable>> locals_;
    int selected_{};
    unsigned revision_{};
    Id pointRevision_{};
    Id stop_{};
    std::string status_;
    Clock::time_point refresh_{}, heartbeat_{};

    Status publishPoints() {
        const auto next = pointRevision_ + 1;
        if (!Alpha::LuaDebug::publish(folder_ / "points", [&](auto& out) { out << next << '\n' << sources_.points(); }))
            return Alpha::Engine::fail("Cannot update Lua breakpoints");
        pointRevision_ = next;
        return {};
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

    Status begin(const Path& root, const Path& session, std::span<const Breakpoint> points = {}) {
        namespace fs = std::filesystem;
        stop();
        std::error_code ec;
        if (!session.is_absolute() || !fs::is_directory(fs::symlink_status(session, ec)) ||
            !fs::is_empty(session, ec) || ec) return Alpha::Engine::fail("Expected an empty Lua debug directory");
        auto project = fs::absolute(root, ec).lexically_normal();
        if (ec || !fs::is_directory(project, ec)) return Alpha::Engine::fail("Missing Lua project root");
        pending_ = session;
        index_.begin(project, points);
        status_ = "Indexing Lua";
        return {};
    }
    bool ready() const { return index_.ready(); }
    Status finish() {
        namespace fs = std::filesystem;
        if (!ready()) return Alpha::Engine::fail("Lua index is not ready");
        auto dir = std::exchange(pending_, {});
        auto sources = index_.take();
        std::error_code ec;
        if (!fs::is_directory(fs::symlink_status(dir, ec)) || !fs::is_empty(dir, ec) || ec)
            return Alpha::Engine::fail("Lua debug directory changed");
        folder_ = std::move(dir);
        sources_ = std::move(sources);
        if (auto result = publishPoints(); !result) {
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
    Status start(const Path& root, const Path& session, std::span<const Breakpoint> points = {}) {
        if (auto result = begin(root, session, points); !result) return result;
        index_.wait();
        return finish();
    }
    Status breakpoints(std::span<const Breakpoint> points) {
        if (!active()) return Alpha::Engine::fail("Lua debugger is stopped");
        sources_.update(points);
        return publishPoints();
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
        if (paused()) return;
        Alpha::IO::InputFile input(folder_ / "state", Alpha::IO::binary);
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
            if (!(input >> id >> frame.line >> Alpha::IO::quoted(frame.function) >> size) || size > 96) return;
            frame.file = sources_.resolve(id);
            locals[i].resize(size);
            for (auto& var : locals[i])
                if (!(input >> Alpha::IO::quoted(var.name) >> Alpha::IO::quoted(var.value))) return;
        }
        input.close();
        std::error_code ec;
        fs::remove(folder_ / "state", ec);
        frames_.swap(frames);
        locals_.swap(locals);
        selected_ = 0;
        stop_ = token;
        ++revision_;
        status_ = "Lua paused";
    }
    void stop() {
        index_.cancel();
        pending_.clear();
        status_ = "Lua stopped";
        if (!active()) return;
        Alpha::LuaDebug::cleanup(folder_);
        folder_.clear();
        sources_ = {};
        frames_.clear();
        locals_.clear();
        heartbeat_ = refresh_ = {};
        selected_ = 0;
        stop_ = 0;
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
