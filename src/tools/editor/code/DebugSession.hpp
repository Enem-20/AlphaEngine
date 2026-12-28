#pragma once

#include "DebugMarkers.hpp"
#include "LuaDebugger.hpp"
#include <Alpha/Engine/Authoring/DebugStream.hpp>
#include <utility>

namespace Editor {
class DebugSession {
    using Path = std::filesystem::path;
    using Breakpoint = NativeDebugger::Breakpoint;
    using Status = Alpha::Engine::Status;
    Path root_, folder_;
    NativeDebugger native_;
    LuaDebugger lua_;
    Alpha::Engine::Authoring::DebugStream stream_;
    unsigned nativeRevision_{}, luaRevision_{};
    bool wasLua_{}, stopping_{};
    std::vector<Breakpoint> nativePoints_, luaPoints_;
    std::string warning_;

    void release() {
        stream_.close();
        lua_.stop();
        if (!folder_.empty()) {
            std::error_code ec;
            std::filesystem::remove(folder_, ec);
            folder_.clear();
        }
        markers.current.clear();
        markers.line = 0;
    }
    void collect() {
        nativePoints_.clear();
        luaPoints_.clear();
        for (const auto& [path, lines] : markers.points) {
            auto& points = path.extension() == ".lua" ? luaPoints_ : nativePoints_;
            for (int line : lines) points.push_back({path,line});
        }
        markers.changed = false;
    }
    void reveal(const NativeDebugger::Frame& frame, auto open) {
        if (frame.file.empty() || frame.line <= 0) return;
        std::error_code ec;
        auto source = std::filesystem::weakly_canonical(root_ / frame.file, ec);
        auto rel = source.lexically_relative(root_);
        if (ec || rel.empty() || *rel.begin() == ".." || !std::filesystem::is_regular_file(source, ec)) return;
        markers.current = source;
        markers.line = frame.line;
        open(source, frame.line);
    }

public:
    DebugMarkers markers;
    ~DebugSession() { stop(); }
    bool active() const { return native_.active(); }
    bool embedded() const { return active() && stream_.active(); }
    auto& stream() { return stream_; }
    bool paused() const { return native_.paused() || lua_.paused(); }
    bool inLua() const { return !native_.paused() && lua_.paused(); }
    const std::string& status() const {
        if (!warning_.empty()) return warning_;
        return inLua() ? lua_.status() : native_.status();
    }
    template<class F>
    decltype(auto) visit(F fn) {
        if (inLua()) return fn(lua_);
        return fn(native_);
    }
    Status start(const Path& root, const Path& binary, DebugLaunch launch = {}) {
        namespace fs = std::filesystem;
        if (active()) return Alpha::Engine::fail("Debug session already running");
        std::error_code ec;
        root_ = fs::canonical(root, ec);
        if (ec) return Alpha::Engine::fail("Missing project directory");
        const auto id = std::chrono::steady_clock::now().time_since_epoch().count();
        auto session = binary.parent_path().parent_path() / ("session-" + std::to_string(id));
        if (!fs::create_directory(session, ec)) return Alpha::Engine::fail("Cannot create debugger session");
        folder_ = session;
        collect();
        warning_.clear();
        auto result = lua_.start(root_, folder_, luaPoints_);
        if (result && launch.embedded) result = stream_.create(folder_);
        if (result) result = native_.start(binary, binary.parent_path(), nativePoints_, folder_, launch);
        if (!result) release();
        nativeRevision_ = luaRevision_ = 0;
        wasLua_ = false;
        return result;
    }
    void poll(auto open, auto output) {
        if (stopping_) return stop();
        if (!active()) return;
        native_.poll();
        if (auto text = native_.takeOutput(); !text.empty()) output(text);
        if (!active()) return release();
        lua_.poll();
        if (markers.changed) {
            collect();
            auto status = native_.breakpoints(nativePoints_);
            auto script = lua_.breakpoints(luaPoints_);
            if (!status) warning_ = status.error();
            else if (!script) warning_ = script.error();
            else warning_.clear();
        }
        if (!paused()) {
            markers.current.clear();
            return;
        }
        bool nowLua = inLua();
        auto& revision = nowLua ? luaRevision_ : nativeRevision_;
        visit([&](auto& debugger) {
            if (debugger.frames().empty() || (revision == debugger.stopRevision() && nowLua == wasLua_)) return;
            revision = debugger.stopRevision();
            wasLua_ = nowLua;
            markers.current.clear();
            for (const auto& entry : debugger.frames())
                if (entry.level == debugger.selectedFrame()) return reveal(entry,open);
        });
    }
    void select(int index, auto open) {
        visit([&](auto& debugger) {
            const auto& frame = debugger.frames().at(index);
            debugger.selectFrame(frame.level);
            reveal(frame, open);
        });
    }
    void requestStop() { stopping_ = active(); }
    void stop() {
        stopping_ = false;
        native_.stop();
        release();
    }
    void resume() { visit([](auto& d) { d.resume(); }); }
    void pause() { native_.pause(); }
    void pauseLua() { if (!paused()) lua_.pause(); }
    void stepIn() { visit([](auto& d) { d.stepIn(); }); }
    void stepOver() { visit([](auto& d) { d.stepOver(); }); }
    void stepOut() { visit([](auto& d) { d.stepOut(); }); }
};
}
