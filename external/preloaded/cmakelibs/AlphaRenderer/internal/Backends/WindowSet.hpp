#pragma once

#include "RenderTypes.hpp"
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_video.h>
#include <array>
#include <map>

namespace Alpha::Engine::Render {

class WindowSet {
public:
    explicit WindowSet(const Host& host) : host_(host) {}
    ~WindowSet();

    void embed(bool enabled) noexcept { embedded_ = enabled; }

    void detach() noexcept {
        views_.clear();
        states_.clear();
        pending_.clear();
        keyboard_ = {};
        focused_ = 0;
        quit_ = false;
    }

    template<class Backend, class Draw>
    Status render(Backend& backend, Snapshot& scene, const std::shared_ptr<const FrameStyle>& style, Draw draw) {
        sync(backend);
        if (pump()) sync(backend);
        if (views_.empty()) return fail("Missing primary window");
        for (auto& view : views_) view.style = style;
        Status result;
        if (quit_) scene.discard();
        else result = draw(std::span<const WindowView>(views_));
        keyboard_ = {};
        for (const auto& view : views_)
            publish(view, backend.presentedFrames(view.id), backend.activePresentMode(view.id));
        return result;
    }

    bool key(std::size_t index, bool pressed) const noexcept;

private:
    struct NativeState {
        WindowId id{};
        detail::WindowInput keys;
        PointerState pointer;
        int restoreWidth{}, restoreHeight{};

        void cancelInput() {
            std::ranges::fill(keys.down, false);
            keys.buttons = 0;
            pointer = {};
        }
    };
    struct Pending {
        detail::WindowEdit edit;
        std::string title, text;
    };

    const Host& host_;
    std::vector<WindowView> views_;
    std::map<SDL_WindowID, NativeState> states_;
    detail::WindowInput keyboard_;
    std::vector<Pending> pending_;
    std::array<SDL_Cursor*, 6> cursors_{};
    SDL_WindowID focused_{};
    bool quit_{}, embedded_{};

    void drain();
    bool pump();
    Status configure(WindowView&, const Pending&);
    void publish(const WindowView&, std::uint64_t frames, PresentMode active);
    void attach(const detail::WindowEdit&, SDL_Window*);
    void report(WindowId, const std::string&) const;

    template<class Backend>
    void sync(Backend& backend) {
        drain();
        using enum detail::WindowOp;
        for (const auto& command : pending_) {
            const auto& edit = command.edit;
            if (edit.op == Create) {
                if (views_.empty()) {
                    attach(edit, backend.mainWindow());
                } else {
                    auto added = backend.addWindow(edit.id, command.title.c_str(), edit.width, edit.height,
                                                   edit.presentMode);
                    if (!added) {
                        if (auto window = host_.windows().get(edit.id)) (void)window->close();
                        report(edit.id, added.error());
                        continue;
                    }
                    attach(edit, *added);
                }
            }
            auto it = std::ranges::lower_bound(views_, edit.id, {}, &WindowView::id);
            if (it == views_.end() || it->id != edit.id) continue;
            if (edit.op == Close) {
                const auto native = SDL_GetWindowID(it->window);
                states_.erase(native);
                if (focused_ == native) focused_ = 0;
                if (auto status = backend.removeWindow(edit.id); !status) report(edit.id, status.error());
                views_.erase(it);
            } else if (auto status = configure(*it, command); !status) {
                report(edit.id, status.error());
            }
        }
    }
};

}
