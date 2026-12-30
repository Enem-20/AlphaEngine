#pragma once

#include "ContextMenu.hpp"
#include "TextInput.hpp"
#include <memory>
#include <type_traits>

namespace Editor {

// Owns only the native presentation of a tab. The document, undo history and
// widgets stay with the calling editor, including across a close from the OS.
class FloatingWindow {
    struct Target {
        UI::Canvas canvas;
        ComponentReader source{};

        ComponentReader reader() const {
            return {this, [](const void* context, const char* type) noexcept -> ComponentView {
                const auto& target = *static_cast<const Target*>(context);
                if (std::string_view(type) == UI::Canvas::type) return {&target.canvas};
                const auto& owner = target.source;
                return owner.find ? owner.find(owner.context, type) : ComponentView{};
            }};
        }
    };

    struct State {
        Runtime& runtime;
        Window window;
        Surface ui{runtime};
        TextInput input;
        ContextMenu<bool> menu;
        static constexpr ContextMenu<bool>::Item menuItems[]{{"Dock", {}, true}};
        std::string title;
        int minWidth, minHeight;
        std::shared_ptr<Target> target;
        std::optional<CursorShape> cursor;
        bool typing{true}, drawing{}, docking{};

        State(Runtime& game, Window handle, std::string_view name, int width, int height)
            : runtime(game), window(handle), title(name), minWidth(width), minHeight(height),
              target(std::make_shared<Target>(UI::Canvas{.window = window.id()})) {}
        ~State() {
            if (window.isOpen()) (void)window.close();
            (void)ui.release();
        }

        // Retain the routing data until presentation, even if a callback docks
        // its tab or reloads the scene before the common Runtime::tick.
        void route(GameFrame& frame, unsigned first) const {
            if (first == frame.commandCount()) return;
            frame.retain(target);
            frame.filterFrom(first, [&](DrawCommand& command) {
                if (command.layer == DrawCommand::Layer::Window) return true;
                auto& reader = command.surface.components;
                if (reader.find) {
                    auto owner = std::make_shared<Target>(target->canvas, reader);
                    reader = owner->reader();
                    frame.retain(std::move(owner));
                } else {
                    reader = target->reader();
                }
                command.layer = DrawCommand::Layer::Window;
                return true;
            });
        }

        Status paint(auto&& render) {
            const bool focused = window.isFocused();
            ui.begin(&window, minWidth, minHeight);
            if (auto status = ui.target(window.id()); !status) return status;
            if (!focused) {
                menu.close();
                ui.mouse = {};
                ui.gestures = {};
                cursor.reset();
            }
            auto& frame = runtime.draw();
            const auto first = frame.commandCount();
            const int bottom = std::max(0, ui.height - 30);
            const Box body{0, 0, ui.width, bottom};
            const Box bar{0, bottom, ui.width, ui.height - bottom};
            const bool opening = (ui.gestures.pressed & RightButton) &&
                                 bar.contains(ui.gestures.pressX, ui.gestures.pressY);
            if (opening) menu.open(int(ui.gestures.pressX), int(ui.gestures.pressY));
            auto* active = focused && !menu.active() ? &window : nullptr;
            const auto events = input.take(active);
            Status result;
            // An opaque command precedes previews, covering any world drawn to all windows.
            if (!frame.fill(0, 0, ui.width, ui.height, ui.color(Palette::background)))
                return fail("Cannot draw detached window");
            ui.region(body, 0, 0, body.w, body.h, [&] {
                if (!active) {
                    ui.mouse = {};
                    ui.gestures = {};
                } else if (!body.contains(ui.gestures.pressX, ui.gestures.pressY)) {
                    ui.gestures.pressed = 0;
                }
                if constexpr (std::is_void_v<decltype(render(ui, active, events, frame))>)
                    render(ui, active, events, frame);
                else
                    result = render(ui, active, events, frame);
            });
            ui.fill(bar, Palette::panel);
            ui.separator({0, bottom, ui.width, 1});
            ui.text({10, bottom + 3, ui.width - 105, 24}, title, Palette::secondary);
            if (ui.button({std::max(0, ui.width - 84), bottom + 3, std::min(78, ui.width), 24}, "Dock"))
                docking = true;
            if (menu.draw(ui, opening ? nullptr : &window, menuItems, 140)) docking = true;
            if (auto status = ui.finish(); !status) return status;
            if (!result) return result;
            if (docking || !window.isOpen()) {
                frame.filterFrom(first, [](auto&) { return false; });
                return {};
            }
            route(frame, first);
            if (focused && cursor != ui.cursor()) {
                if (auto status = window.setCursor(ui.cursor()); !status) return status;
                cursor = ui.cursor();
            }
            return input.listen(focused && typing && !menu.active(), &window);
        }
    };
    std::unique_ptr<State> state_;

  public:
    Status open(Runtime& runtime, std::string_view title, std::uint32_t width, std::uint32_t height,
                int minWidth = 1024, int minHeight = 600) {
        if (active()) return {};
        if (minWidth <= 0 || minHeight <= 0) return fail("Invalid minimum layout size");
        auto created = runtime.windows().create(title, width, height);
        if (!created) return fail(created.error());
        state_ = std::make_unique<State>(runtime, *created, title, minWidth, minHeight);
        return {};
    }
    bool active() const { return state_ && state_->window.isOpen(); }
    bool focused() const { return active() && state_->window.isFocused(); }
    Window* window() { return active() ? &state_->window : nullptr; }
    void style(const Surface& main) { if (state_) state_->ui.inherit(main); }
    void listen(bool on) { if (state_) state_->typing = on; }
    Status dock() {
        if (!state_) return {};
        if (state_->drawing) {
            state_->docking = true;
            return {};
        }
        if (active())
            if (auto status = state_->window.close(); !status) return status;
        auto status = state_->ui.release();
        state_.reset();
        return status;
    }
    Status draw(float, auto&& render) {
        if (!active()) return dock();
        state_->drawing = true;
        auto status = state_->runtime.draw().batch([&] { return state_->paint(render); });
        state_->drawing = false;
        if (state_->docking || !active()) {
            auto closed = dock();
            if (status) return closed;
        }
        return status;
    }
};

}
