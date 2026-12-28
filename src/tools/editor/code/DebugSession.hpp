#pragma once

#include "DebugNavigation.hpp"
#include "LuaDebugger.hpp"
#include "NativeDebugger.hpp"
#include <Alpha/Engine/Authoring/DebugStream.hpp>
#include <optional>

namespace Editor {
class DebugSession {
    using Path = std::filesystem::path;
    using Status = Alpha::Engine::Status;
    struct Launch {
        Path binary;
        DebugLaunch options;
    };
    DebugWorkspace workspace_;
    DebugNavigation navigation_;
    DebugBreakpoints points_;
    NativeDebugger native_;
    LuaDebugger lua_;
    Alpha::Engine::Authoring::DebugStream stream_;
    std::optional<Launch> pending_;
    bool stopping_{};
    std::string warning_;

    void release() {
        pending_.reset();
        stream_.close();
        lua_.stop();
        native_.stop(workspace_.retire());
        navigation_.reset(markers);
        stopping_ = false;
    }
    Status launch() {
        if (auto result = lua_.finish(); !result) return result;
        auto [binary, options] = std::move(*pending_);
        pending_.reset();
        if (auto result = points_.beforeLaunch(markers, lua_); !result) return result;
        if (options.embedded)
            if (auto result = stream_.create(workspace_.folder()); !result) return result;
        return native_.start(binary, binary.parent_path(), points_.native(), workspace_.folder(), options);
    }

  public:
    DebugMarkers markers;
    ~DebugSession() { stop(); }
    bool active() const { return pending_ || native_.active(); }
    bool embedded() const { return native_.active() && stream_.active(); }
    auto& stream() { return stream_; }
    bool paused() const { return native_.paused() || lua_.paused(); }
    bool inLua() const { return !native_.paused() && lua_.paused(); }
    const std::string& status() const {
        static const std::string indexing = "Indexing scripts";
        if (pending_) return indexing;
        if (!warning_.empty()) return warning_;
        return inLua() ? lua_.status() : native_.status();
    }
    template<class F>
    decltype(auto) visit(F fn) {
        if (inLua()) return fn(lua_);
        return fn(native_);
    }
    Status start(const Path& root, const Path& binary, DebugLaunch options = {}) {
        if (active()) return Alpha::Engine::fail("Debug session already running");
        if (auto result = workspace_.create(root, binary); !result) return result;
        warning_.clear();
        points_.prepare(markers);
        if (auto result = lua_.begin(workspace_.root(), workspace_.folder(), points_.lua()); !result) {
            release();
            return result;
        }
        pending_.emplace(binary, options);
        return {};
    }
    void poll(auto open, auto output) {
        if (stopping_) return stop();
        if (pending_) {
            if (!lua_.ready()) return;
            if (auto result = launch(); !result) {
                warning_ = result.error();
                output(warning_);
                return release();
            }
        }
        if (!active()) return;
        points_.synchronize(markers, native_, lua_, warning_);
        native_.poll();
        if (auto text = native_.takeOutput(); !text.empty()) output(text);
        if (!native_.active()) return release();
        lua_.poll();
        if (!paused()) return navigation_.reset(markers);
        visit([&](auto& debugger) { navigation_.follow(debugger, inLua(), workspace_, markers, open); });
    }
    void select(int index, auto open) {
        visit([&](auto& debugger) {
            if (index < 0 || std::size_t(index) >= debugger.frames().size()) return;
            const auto& frame = debugger.frames()[index];
            debugger.selectFrame(frame.level);
            navigation_.reset(markers);
            navigation_.follow(debugger, inLua(), workspace_, markers, open);
        });
    }
    void requestStop() { stopping_ = active(); }
    void stop() {
        warning_.clear();
        release();
    }
    void resume() { visit([](auto& d) { d.resume(); }); }
    void pause() { native_.pause(); }
    void pauseLua() { if (!paused() && native_.active()) lua_.pause(); }
    void stepIn() { visit([](auto& d) { d.stepIn(); }); }
    void stepOver() { visit([](auto& d) { d.stepOver(); }); }
    void stepOut() { visit([](auto& d) { d.stepOut(); }); }
};
}
