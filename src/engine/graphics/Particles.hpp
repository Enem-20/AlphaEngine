#pragma once
#include <cmath>
#include <cstdint>
#include <initializer_list>

namespace Alpha::Engine {
struct ParticleEmitter {
    float rate{45}, life{1.2f}, speed{200}, spread{52}, direction{-90};
    float gravity{320}, wind{}, startSize{5}, endSize{1}, burst{24};
    unsigned startColor{0xffe499}, endColor{0xbc4b26};
    bool operator==(const ParticleEmitter&) const = default;
};

// Caller owns the budget. A full emitter drops excess births, never queues a
// backlog.
template <unsigned Capacity> class ParticlePool {
    static_assert(Capacity > 0);
    struct Particle {
        float x, y, vx, vy, age;
    };
    Particle items_[Capacity];
    unsigned used_{};
    std::uint32_t state_{1};
    float credit_{};
    float random() {
        state_ = state_ * 1664525u + 1013904223u;
        return float(state_ >> 8) * (1.f / 16777216.f);
    }
    static unsigned color(unsigned a, unsigned b, float t) {
        unsigned result{};
        for (unsigned shift : {0, 8, 16}) {
            float from = (a >> shift) & 255;
            float to = (b >> shift) & 255;
            result |= unsigned(from + (to - from) * t) << shift;
        }
        return result;
    }
    void spawn(const ParticleEmitter& spec, unsigned count) {
        while (count && used_ < Capacity) {
            float angle = (spec.direction + spec.spread * (random() - .5f)) * .01745329252f;
            float speed = spec.speed * (.5f + .5f * random());
            items_[used_++] = {0, 0, speed * std::cos(angle), speed * std::sin(angle), 0};
            --count;
        }
    }

  public:
    unsigned size() const { return used_; }
    void restart(const ParticleEmitter& spec, std::uint32_t seed = 1) {
        state_ = seed;
        credit_ = 0;
        used_ = 0;
        if (spec.burst > 0) spawn(spec, spec.burst >= Capacity ? Capacity : unsigned(spec.burst));
    }
    void update(const ParticleEmitter& spec, float dt, bool emitting = true) {
        if (!(dt > 0 && dt <= 1)) return;
        for (unsigned i = 0; i < used_;) {
            auto& p = items_[i];
            p.age += dt;
            if (!(p.age < spec.life)) {
                p = items_[--used_];
                continue;
            }
            p.x += (p.vx + .5f * spec.wind * dt) * dt;
            p.y += (p.vy + .5f * spec.gravity * dt) * dt;
            p.vx += spec.wind * dt;
            p.vy += spec.gravity * dt;
            ++i;
        }
        if (emitting && spec.rate > 0) {
            credit_ += spec.rate * dt;
            unsigned count = credit_ >= Capacity ? Capacity : unsigned(credit_);
            credit_ = credit_ >= Capacity ? 0 : credit_ - count;
            spawn(spec, count);
        }
    }
    bool visit(const ParticleEmitter& spec, auto&& draw) const {
        for (unsigned i = 0; i < used_; ++i) {
            const auto& p = items_[i];
            if (!(p.age < spec.life)) continue;
            float t = p.age / spec.life;
            float size = spec.startSize + (spec.endSize - spec.startSize) * t;
            if (size > 0 && !draw(p.x, p.y, size, color(spec.startColor, spec.endColor, t))) return false;
        }
        return true;
    }
    bool draw(auto& frame, const ParticleEmitter& spec, int x, int y) const {
        return visit(spec, [&](float dx, float dy, float extent, unsigned rgb) {
            const int size = extent < 1 ? 1 : int(extent);
            return frame.fill(x + int(dx) - size / 2, y + int(dy) - size / 2, size, size, rgb);
        });
    }
};
} // namespace Alpha::Engine
