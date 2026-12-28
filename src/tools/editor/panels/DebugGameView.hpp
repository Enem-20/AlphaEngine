#pragma once

#include "DebugSession.hpp"
#include "Surface.hpp"
#include <algorithm>
#include <cmath>

namespace Editor {
class DebugGameView {
    using Stream = Alpha::Engine::Authoring::DebugStream;
    std::span<const std::uint8_t> pixels_;
    unsigned width_{}, height_{}, revision_{};
    Box picture_{};
    bool focused_{};

    static bool shortcut(const InputEvent& event) {
        return event.type == InputEventType::KeyDown &&
               ((event.key == Key::F5 && hasModifier(event.modifiers,KeyModifier::Shift)) ||
                (event.key == Key::F9 && hasModifier(event.modifiers,KeyModifier::Control)));
    }
    Status present(GameFrame& frame) const {
        return frame.batch([&]() -> Status {
            auto page = frame.bind({nullptr,width_,height_,revision_,pixels_.data()});
            if (!page) return fail(page.error());
            short l = short(picture_.x), t = short(picture_.y);
            short r = short(l + picture_.w), b = short(t + picture_.h);
            DrawCommand quad{{{l,t},{r,t},{r,b},{l,b}},0xffffff,0,0,
                              static_cast<unsigned short>(width_),static_cast<unsigned short>(height_),{.page=*page}};
            if (!frame.submit(quad)) return fail("Cannot draw debug game");
            return {};
        });
    }

public:
    bool focused() const { return focused_; }
    Box picture() const { return picture_; }
    void release(Stream& stream) {
        if (focused_) stream.send({.type=InputEventType::FocusLost});
        focused_ = false;
    }
    void hide(Stream& stream) {
        release(stream);
        picture_ = {};
    }
    void clear() {
        pixels_ = {};
        picture_ = {};
        width_ = height_ = 0;
        focused_ = false;
    }
    bool route(Stream& stream, std::span<const InputEvent> events, float scaleX, float scaleY) {
        using Type = InputEventType;
        if (!picture_.w || !picture_.h) return false;
        for (const auto& event : events) {
            if (event.type == Type::FocusLost ||
                (event.type == Type::KeyDown && event.key == Key::Escape && hasModifier(event.modifiers, KeyModifier::Shift))) {
                const bool captured = focused_;
                release(stream);
                return captured;
            }
            const float x = event.x * scaleX - picture_.x, y = event.y * scaleY - picture_.y;
            const bool inside = x >= 0 && x < picture_.w && y >= 0 && y < picture_.h;
            if (event.type == Type::MouseDown) {
                if (!inside) {
                    release(stream);
                    return false;
                }
                focused_ = true;
            }
            if (!focused_ || event.type == Type::FileDrop) continue;
            if (event.type == Type::KeyDown || event.type == Type::KeyUp || event.type == Type::Text) {
                if (!shortcut(event)) stream.send(event);
                continue;
            }
            if (!inside && event.type == Type::MouseWheel) continue;
            auto mapped = event;
            mapped.x = x * width_ / picture_.w;
            mapped.y = y * height_ / picture_.h;
            mapped.deltaX *= scaleX * width_ / picture_.w;
            mapped.deltaY *= scaleY * height_ / picture_.h;
            stream.send(mapped);
        }
        return focused_;
    }
    bool input(DebugSession& session, Window* window, const Surface& ui, bool blocked) {
        if (!session.embedded()) {
            clear();
            return false;
        }
        if (!window || blocked || session.paused() || !window->isFocused()) {
            release(session.stream());
            return false;
        }
        if (!focused_ && !ui.gestures.pressed) return false;
        auto input = window->input();
        if (!input) {
            release(session.stream());
            return false;
        }
        const bool captured = focused_;
        return route(session.stream(), input->events, float(ui.width)/std::max(1u,window->width().value_or(ui.width)),
                     float(ui.height)/std::max(1u,window->height().value_or(ui.height))) || captured;
    }
    Status draw(Stream& stream, bool paused, GraphicsBackend backend, Surface& ui, GameFrame& frame, Box region) {
        if (stream.read(pixels_,width_,height_) && !++revision_) ++revision_;
        const int bar = 30;
        ui.fill({region.x,region.y,region.w,bar},Palette::background);
        ui.text({region.x+10,region.y,region.w-16,bar},
                backend == GraphicsBackend::Vulkan ? "Game   /   Vulkan" : "Game   /   OpenGL",Palette::heading);
        if (region.w > 160)
            ui.text({region.x+146,region.y,region.w-154,bar},
                    paused ? "Paused" : focused_ ? "Shift+Esc to release input" : "Click to focus",Palette::secondary);
        region.y += bar;
        region.h -= bar;
        if (region.w < 1 || region.h < 1) {
            hide(stream);
            return {};
        }
        if (pixels_.empty()) {
            ui.fill(region,Palette::inset);
            ui.text(region,paused ? "Paused before the first frame" : "Waiting for the first frame...",Palette::secondary,true);
            return {};
        }
        const auto scale = std::min(double(region.w)/width_,double(region.h)/height_);
        const int w = std::max(1,int(std::round(width_*scale))), h = std::max(1,int(std::round(height_*scale)));
        picture_ = {region.x+(region.w-w)/2,region.y+(region.h-h)/2,w,h};
        const int right = picture_.x + w, bottom = picture_.y + h;
        if (w < region.w) {
            ui.fill({region.x,region.y,picture_.x-region.x,h},Palette::inset);
            ui.fill({right,region.y,region.x+region.w-right,h},Palette::inset);
        }
        if (h < region.h) {
            ui.fill({region.x,region.y,w,picture_.y-region.y},Palette::inset);
            ui.fill({region.x,bottom,w,region.y+region.h-bottom},Palette::inset);
        }
        return present(frame);
    }
};
}
