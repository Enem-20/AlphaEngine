#pragma once

#include "../RenderTypes.hpp"
#include <chrono>
#include <map>
#include <optional>
#include <utility>

namespace Alpha::Engine::Render::GL {

class TextureCache {
public:
    using Key = std::pair<TextureHandle, MaterialFilter>;

private:
    using Clock = std::chrono::steady_clock;
    struct Image {
        unsigned id{};
        std::uint32_t width{}, height{};
        bool used{}, shared{};
        std::uint64_t bytes() const { return std::uint64_t{width} * height * 4; }
        unsigned activate(bool sharing) {
            used = true;
            shared |= sharing;
            return id;
        }
    };
    using Images = std::map<Key, Image>;
    struct Idle {
        Images::node_type node;
        Clock::time_point since;
        unsigned frame;
    };
    static constexpr std::uint64_t budget = 16ull << 20;
    static constexpr unsigned limit = 64;
    Images images_;
    std::vector<Idle> idle_;
    std::uint64_t bytes_{};
    unsigned frame_{};

    Images::node_type take(auto it) {
        auto node = std::move(it->node);
        bytes_ -= node.mapped().bytes();
        idle_.erase(it);
        return node;
    }
    void discard(const auto& gl) {
        auto node = take(idle_.begin());
        gl.deleteTextures(1, &node.mapped().id);
    }
    bool expired(Clock::time_point now) const {
        return !idle_.empty() && (frame_ - idle_.front().frame >= 120 ||
                                  now - idle_.front().since >= std::chrono::seconds(2));
    }
    void expire(const auto& gl, Clock::time_point now) {
        while (expired(now)) discard(gl);
    }
    void retain(const auto& gl, Images::node_type node, Clock::time_point now) {
        const auto size = node.mapped().bytes();
        if (size > budget) {
            gl.deleteTextures(1, &node.mapped().id);
            return;
        }
        while (idle_.size() >= limit || bytes_ > budget - size) discard(gl);
        bytes_ += size;
        idle_.push_back({std::move(node), now, frame_});
    }

    Images::node_type slot(Key key, const Image& requested) {
        auto reusable = idle_.end();
        for (auto it = idle_.begin(); it != idle_.end(); ++it) {
            if (it->node.key() == key) return take(it);
            if (requested.shared || reusable != idle_.end() || it->node.key().second != key.second) continue;
            const auto& image = it->node.mapped();
            if (!image.shared && image.width == requested.width && image.height == requested.height)
                reusable = it;
        }
        return reusable == idle_.end() ? Images::node_type{} : take(reusable);
    }

    static Result<unsigned> upload(const auto& gl, Key key, const Texture* pixels, const Images::node_type& node) {
        auto id = gl.upload(pixels, key.second, node ? node.mapped().id : 0);
        if (!id && node) gl.deleteTextures(1, &node.mapped().id);
        return id;
    }

    void store(Key key, Image image, Images::node_type node) {
        if (!node) {
            images_.emplace(key, image);
            return;
        }
        node.key() = key;
        node.mapped() = image;
        images_.insert(std::move(node));
    }

public:
    std::uint64_t activeBytes() const noexcept {
        std::uint64_t result{};
        for (const auto& [_, image] : images_) result += image.bytes();
        return result;
    }
    std::uint64_t cachedBytes() const noexcept { return bytes_; }

    Result<unsigned> resolve(const auto& gl, Key key, const Texture* pixels, bool shared, bool& uploaded,
                             std::optional<Clock::time_point> now = {}) {
        if (auto active = images_.find(key); active != images_.end()) return active->second.activate(shared);
        if (!idle_.empty()) expire(gl, now ? *now : Clock::now());
        Image image{0, pixels ? pixels->width : 1u, pixels ? pixels->height : 1u, true, shared};
        auto node = slot(key, image);
        if (node && node.key() == key)
            return images_.insert(std::move(node)).position->second.activate(shared);
        auto id = upload(gl, key, pixels, node);
        if (!id) return id;
        image.id = *id;
        store(key, image, std::move(node));
        uploaded = true;
        return id;
    }

    void collect(const auto& gl, Clock::time_point now = Clock::now()) {
        ++frame_;
        expire(gl, now);
        for (auto it = images_.begin(); it != images_.end();) {
            if (std::exchange(it->second.used, false)) ++it;
            else retain(gl, images_.extract(it++), now);
        }
    }

    Status idle(auto&& withContext, std::optional<Clock::time_point> now = {}) {
        if (images_.empty() && idle_.empty()) return {};
        ++frame_;
        const auto at = now ? *now : Clock::now();
        if (images_.empty() && !expired(at)) return {};
        return withContext([&](const auto& gl) {
            expire(gl, at);
            while (!images_.empty()) retain(gl, images_.extract(images_.begin()), at);
        });
    }

    void clear(const auto& gl) {
        while (!idle_.empty()) discard(gl);
        for (const auto& [key, image] : images_) gl.deleteTextures(1, &image.id);
        images_.clear();
    }
};

}
