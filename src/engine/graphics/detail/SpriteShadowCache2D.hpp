#pragma once

#include <Alpha/Engine/SpriteShadow2D.hpp>
#include <bit>
#include <map>
#include <optional>
#include <string>

namespace Alpha::Engine::detail {
class SpriteShadowCache2D {
    using Shape = Alpha::Engine::Occluder2D;
    using Mask = Alpha::Engine::SpriteShadow2D;

    struct Key {
        std::string source, texture;
        unsigned frame;
        std::array<unsigned, 5> sampling;
        auto operator<=>(const Key&) const = default;
    };

    struct Caster {
        const Material* material;
        Point2D centre, size;
        bool mirrored;
        std::optional<Shape> fallback;
        Key key;
        bool operator==(const Caster&) const = default;
    };

    struct CachedMask {
        std::optional<Mask> mask;
        std::optional<std::uint64_t> revision;
        std::uint64_t used{};
    };

    std::vector<Caster> current_, previous_;
    std::size_t count_{};
    std::vector<Shape> shapes_;
    std::map<Key, CachedMask> masks_;
    std::uint64_t revision_{}, update_{};

  public:
    void begin() { count_ = 0; }

    void add(const Material* material, Point2D centre, Point2D size,
             unsigned frame = 0, bool mirrored = false, std::optional<Shape> fallback = {}) {
        if (!material) return;
        if (count_ == current_.size()) current_.emplace_back();
        auto& caster = current_[count_++];
        const auto bits = [](float value) { return std::bit_cast<unsigned>(value); };
        caster.material = material;
        caster.centre = centre;
        caster.size = size;
        caster.mirrored = mirrored;
        caster.fallback = fallback;
        caster.key.source = material->source;
        caster.key.texture = material->texture;
        caster.key.frame = frame;
        caster.key.sampling = {bits(material->offsetU), bits(material->offsetV), bits(material->scaleU),
                               bits(material->scaleV), bits(material->a)};
    }

    void update(const auto& resources, std::uint64_t revision, auto& lights) {
        current_.resize(count_);
        if ((current_.empty() && previous_.empty()) || (revision == revision_ && current_ == previous_)) return;
        revision_ = revision;
        ++update_;
        shapes_.clear();
        for (const auto& caster : current_) {
            auto& cached = masks_.try_emplace(caster.key).first->second;
            cached.used = update_;
            if (cached.revision != revision) {
                auto mask = Mask::load(resources, *caster.material, caster.key.frame);
                if (mask) cached.mask = std::move(*mask);
                else cached.mask.reset();
                cached.revision = revision;
            }
            if (cached.mask) cached.mask->place(shapes_, caster.centre, caster.size, caster.mirrored);
            else {
                auto shape = caster.fallback.value_or(Shape{{}, caster.size * .5f});
                shape.centre = shape.centre + caster.centre;
                shapes_.push_back(shape);
            }
        }
        if (masks_.size() > 64)
            std::erase_if(masks_, [&](const auto& entry) { return entry.second.used != update_; });
        lights.spriteShadows(shapes_);
        previous_.swap(current_);
    }
};
}
