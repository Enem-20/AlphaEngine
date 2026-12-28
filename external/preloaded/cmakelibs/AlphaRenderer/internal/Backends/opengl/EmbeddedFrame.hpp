#pragma once

#include "GraphTargets.hpp"
#include <memory>

namespace Alpha::Engine::Render::GL {

class EmbeddedFrame {
    FrameOutput output_;
    FrameTarget target_;
    PFNGLREADPIXELSPROC read_{};
    std::unique_ptr<std::uint8_t[]> pixels_;
    std::size_t capacity_{};

    Status resize(auto& gl, int width, int height) {
        auto& fb = gl.framebuffers;
        const auto limit = std::min(gl.maxTextureSize, fb.maxSize);
        if (width <= 0 || height <= 0 || width > limit || height > limit ||
            static_cast<unsigned>(width) > FrameOutput::maxWidth ||
            static_cast<unsigned>(height) > FrameOutput::maxHeight)
            return fail("Invalid embedded framebuffer size");
        fb.screen = 0;
        if (auto status = target_.configure(gl, {width, height, false, true}); !status) return status;
        fb.screen = target_.samples ? target_.samples : target_.output;
        if (!target_.samples) gl.msaaSamples = 1;
        const auto bytes = static_cast<std::size_t>(width) * height * 4;
        if (output_.publish && (bytes > capacity_ || (capacity_ > 65536 && bytes < capacity_ / 2))) {
            pixels_ = std::make_unique_for_overwrite<std::uint8_t[]>(bytes);
            capacity_ = bytes;
        }
        return {};
    }

public:
    explicit EmbeddedFrame(FrameOutput output = {}) : output_(output) {}

    Status open(auto& gl, int width, int height) {
        if (auto status = gl.framebuffers.init(gl.profile); !status) return status;
        if (!gl.framebuffers.bind) return fail("Embedded rendering requires OpenGL framebuffer objects");
        if (auto status = load(read_, "glReadPixels"); !status) return status;
        return resize(gl, width, height);
    }

    void retire(auto& pending) const { target_.retire(pending); }
    void release(const auto& gl) { target_.drop(gl); }

    Status draw(auto& gl, auto render) {
        int width{}, height{};
        if (!SDL_GetWindowSize(gl.window, &width, &height)) return fail(SDL_GetError());
        if (target_.spec.w != width || target_.spec.h != height) {
            if (auto status = resize(gl, width, height); !status) return status;
        }
        const auto& fb = gl.framebuffers;
        fb.bind(GL_FRAMEBUFFER, fb.screen);
        if (auto status = render(width, height); !status) return status;
        if (!output_.publish) return {};
        if (target_.samples) {
            target_.resolve(fb);
            fb.bind(GL_FRAMEBUFFER, target_.output);
        }
        read_(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels_.get());
        if (auto status = gl.checkGL(); !status) return status;
        output_.publish(output_.context, pixels_.get(), width, height, true);
        return {};
    }
};

}
