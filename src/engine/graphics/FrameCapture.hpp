#pragma once

#if !ALPHA_PS1
#include <Alpha/Engine/GameFrame.hpp>
#include <Alpha/Engine/WorldProfile.hpp>
#include <Alpha/Contracts/Graphics.hpp>
#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace Alpha::Engine {

class FrameCapture {
public:
    enum class Kind { Sprites, Triangles, Mesh, Fullscreen, Compute };
    struct Image {
        std::string name;
        std::uint64_t version{};
        std::uint32_t width{}, height{};
        // Local to the captured frame. Classic bindings have no table slot.
        std::uint32_t slot{UINT32_MAX};
        MaterialFilter filter{};
    };
    struct Draw {
        Kind kind{};
        std::string pass, target, shader;
        std::vector<Image> textures;
        std::size_t instances{}, triangles{};
        MaterialBlend blend{};
        MaterialFilter filter{};
        RasterState state{};

        bool indexedTextures() const noexcept {
            return !textures.empty() && textures.front().slot != UINT32_MAX;
        }
    };
    struct Snapshot {
        GraphicsBackend backend{};
        std::vector<Draw> draws;
        bool graph{};
    };

    class Scope {
        GameFrame* frame_;
        FrameCapture* previous_;
    public:
        Scope(GameFrame* frame, FrameCapture& capture) noexcept
            : frame_(frame), previous_(frame ? std::exchange(frame->capture_, &capture) : nullptr) {}
        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;
        ~Scope() { if (frame_) frame_->capture_ = previous_; }
    };

private:
    std::shared_ptr<Snapshot> data_;
    std::size_t visible_{};
    bool pending_{};
    const WorldProfile* world_{};

public:
    FrameCapture() = default;
    explicit FrameCapture(const WorldProfile& world) noexcept : world_(&world) {}
    FrameCapture(WorldProfile&&) = delete;
    const WorldProfile* world() const noexcept { return world_; }
    static const WorldProfile* world(const GameFrame& frame) noexcept {
        return frame.capture_ ? frame.capture_->world_ : nullptr;
    }
    static const WorldProfile* world(const RenderFrame* frame) noexcept {
        return frame && frame->capture ? frame->capture->world_ : nullptr;
    }
    FrameCapture(const FrameCapture&) = delete;
    FrameCapture& operator=(const FrameCapture&) = delete;

    void request() {
        data_ = std::make_shared<Snapshot>();
        visible_ = 0;
        pending_ = true;
    }
    void clear() noexcept {
        data_.reset();
        visible_ = 0;
        pending_ = false;
    }
    bool pending() const noexcept { return pending_; }
    const Snapshot* snapshot() const noexcept { return pending_ ? nullptr : data_.get(); }
    std::size_t visible() const noexcept { return visible_; }
    void show(std::size_t count) noexcept {
        visible_ = data_ ? std::min(count, data_->draws.size()) : 0;
    }
    [[nodiscard]] Scope attach(GameFrame& frame) noexcept {
        return {data_ || world_ ? &frame : nullptr, *this};
    }
    std::weak_ptr<const Snapshot> publish(Snapshot result) {
        if (!pending_) return {};
        *data_ = std::move(result);
        visible_ = data_->draws.size();
        pending_ = false;
        return data_;
    }
};
}
#endif
