#pragma once

#include "core/SettingsState.hpp"
#include "modules/ModuleRegistry.hpp"

namespace Alpha::Engine::detail {

class WindowHandoff {
    WindowRegistry& windows_;
    const Host& host_;
    const SettingsState& settings_;
    Plugin& next_;
    Plugin* suspended_{};

    void connect() {
        const auto video = settings_.snapshot().graphics;
        windows_.connect(host_.windowTitle, video.width, video.height, video.mode(), video.fullscreen);
    }

public:
    WindowHandoff(WindowRegistry& windows, const Host& host, const SettingsState& settings,
                  Plugin& next, Plugin* previous)
        : windows_(windows), host_(host), settings_(settings), next_(next) {
        if (!previous) return;
        auto* provider = previous->api->service<WindowProvider>();
        if (provider && provider->suspend && provider->suspend(previous->state)) suspended_ = previous;
    }

    WindowHandoff(const WindowHandoff&) = delete;
    WindowHandoff& operator=(const WindowHandoff&) = delete;

    void commit() {
        suspended_ = nullptr;
        if (next_.api->service<WindowProvider>() && !host_.headless && host_.graphics.backend != GraphicsBackend::None)
            connect();
    }

    ~WindowHandoff() {
        if (!suspended_) return;
        next_.destroyState();
        if (suspended_->api->service<WindowProvider>()->resume(suspended_->state)) connect();
        else {
            windows_.disconnect();
            host_.log(host_.context, "Cannot restore the previous window provider");
        }
    }
};

}
