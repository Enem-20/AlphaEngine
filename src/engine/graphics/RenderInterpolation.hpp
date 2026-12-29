#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Engine/Levels/Hierarchy.hpp>
#include <Alpha/Engine/detail/GameArenas.hpp>
#include <bit>
#include <cmath>
#include <cstdint>
#include <new>

namespace Alpha::Engine {
namespace detail { struct World; }

// Capture immediately before a simulation tick, then prepare once per displayed
// frame. Published poses stay at stable addresses until the next capture.
// The simulation owns the current endpoint. No object pointers survive a call.
class RenderInterpolation {
#if ALPHA_PS1
    using Id = unsigned;
    using Index = unsigned short;
#else
    using Id = std::uint64_t;
    using Index = unsigned;
#endif
    static constexpr Index none = Index(-1);
    struct Sample {
        Id id{};
        Transform before;
        mutable Transform display;
        Index parent{none}, head{none}, next{none}, order{};
        unsigned char mark{};
        bool visible{}, cut{}, translated{};
    };
    template<auto Field> struct Column {
        Sample* samples;
        auto& operator[](unsigned i) { return samples[i].*Field; }
    };
    Sample* samples_{};
    unsigned count_{}, capacity_{}, version_{}, hierarchy_{};
    float distance_{};
    static unsigned version(const auto& scenes) {
        if constexpr (requires { scenes.revision(); }) return scenes.revision();
        return 0;
    }
    static unsigned hierarchy(const auto& scenes) {
        if constexpr (requires { scenes.hierarchyRevision(); }) return scenes.hierarchyRevision();
        return 0;
    }
    static int parent(const auto& scenes, unsigned i) {
        if constexpr (requires { scenes.parent(i); }) return scenes.parent(i);
        return -1;
    }
    Sample* find(Id id) const noexcept {
        if (!id || !count_) return nullptr;
        for (auto i = samples_[id % count_].head; i != none; i = samples_[i].next)
            if (samples_[i].id == id) return &samples_[i];
        return nullptr;
    }
    // Object is a mutable legacy module view. Only graphics processors get
    // this pointer, and only to the detached display copy.
    friend struct detail::World;
    Transform* visual(Id id) const noexcept {
        auto* item = find(id);
        return item && item->visible ? &item->display : nullptr;
    }
    static bool same(float a, float b) {
        // Comparing equal axis values does not require soft-float on PS1.
        return std::bit_cast<unsigned>(a) == std::bit_cast<unsigned>(b);
    }
    static bool same(Vec3 a, Vec3 b) { return same(a.x,b.x) && same(a.y,b.y) && same(a.z,b.z); }
    static Vec3 rotation(Vec3 a, Vec3 b, float alpha) {
        auto angle = [alpha](float from, float to) {
            if (same(from,to)) return from;
            float delta = to - from;
            if (delta > 180 || delta < -180) {
                delta = std::fmod(delta, 360.f);
                if (delta > 180) delta -= 360;
                else if (delta < -180) delta += 360;
            }
            return from + delta * alpha;
        };
        if (int(same(a.x,b.x)) + same(a.y,b.y) + same(a.z,b.z) >= 2)
            return {angle(a.x,b.x), angle(a.y,b.y), angle(a.z,b.z)};
        // Euler coordinates can jump on all three axes near a pole. Blend
        // equivalent orientations in the same quaternion hemisphere.
        struct Quaternion { float x, y, z, w; };
        auto orientation = [](Vec3 degrees) {
            constexpr float half = Levels::Basis::rad * .5f;
            const float sx = std::sin(degrees.x*half), cx = std::cos(degrees.x*half);
            const float sy = std::sin(degrees.y*half), cy = std::cos(degrees.y*half);
            const float sz = std::sin(degrees.z*half), cz = std::cos(degrees.z*half);
            return Quaternion{sx*cy*cz - cx*sy*sz, cx*sy*cz + sx*cy*sz,
                              cx*cy*sz - sx*sy*cz, cx*cy*cz + sx*sy*sz};
        };
        auto p = orientation(a), q = orientation(b);
        const float u = 1-alpha, v = (p.x*q.x+p.y*q.y+p.z*q.z+p.w*q.w < 0) ? -alpha : alpha;
        const float x = u*p.x+v*q.x, y = u*p.y+v*q.y, z = u*p.z+v*q.z, w = u*p.w+v*q.w;
        const float k = 2.f/(x*x+y*y+z*z+w*w);
        Levels::Basis basis({});
        basis.right = {1-k*(y*y+z*z), k*(x*y+w*z), k*(x*z-w*y)};
        basis.up = {k*(x*y-w*z), 1-k*(x*x+z*z), k*(y*z+w*x)};
        basis.back = {k*(x*z+w*y), k*(y*z-w*x), 1-k*(x*x+y*y)};
        return basis.angles();
    }
    static Transform blend(const Transform& a, const Transform& b, float alpha, bool translated) {
        if (alpha <= 0) return a;
        auto lerp = [alpha](float x, float y) { return same(x,y) ? x : x + (y-x)*alpha; };
        auto vector = [&](Vec3 x, Vec3 y) { return Vec3{lerp(x.x,y.x), lerp(x.y,y.y), lerp(x.z,y.z)}; };
        return {vector(a.position,b.position), translated ? a.rotation : rotation(a.rotation,b.rotation,alpha),
                translated ? a.scale : vector(a.scale,b.scale)};
    }
    bool jumped(Vec3 a, Vec3 b) const {
        if (!(distance_ > 0)) return false;
        const float x = a.x-b.x, y = a.y-b.y, z = a.z-b.z;
        return x*x + y*y + z*z > distance_*distance_;
    }

public:
    RenderInterpolation() = default;
    RenderInterpolation(const RenderInterpolation&) = delete;
    RenderInterpolation& operator=(const RenderInterpolation&) = delete;
    ~RenderInterpolation() { reset(); }

    void teleportDistance(float distance) noexcept { distance_ = distance; }
    unsigned bytes() const noexcept { return unsigned(capacity_ * sizeof(Sample)); }
    void reset() noexcept {
        if (samples_) detail::sceneArena().release(samples_);
        samples_ = nullptr;
        capacity_ = count_ = 0;
    }
    // Called after an explicit teleport, before prepare. Invalidate the
    // descendants in hierarchy order even if the parent moved only slightly.
    void reset(Id id) noexcept {
        if (auto* item = find(id)) {
            item->cut = true;
            for (unsigned n = 0; n < count_; ++n) {
                auto& s = samples_[samples_[n].order];
                if (s.parent != none && samples_[s.parent].cut) s.cut = true;
                if (s.cut) s.visible = false;
            }
        }
    }
    [[nodiscard]] Status capture(auto& runtime, auto& scenes) {
        const auto size = scenes.objectCount();
        if (size > none || size > (~0u / sizeof(Sample))) return fail("Interpolation capacity exceeded");
        if (capacity_ < size) {
            // The previous endpoints are about to be replaced. Return their
            // storage before growing so a fixed arena needs only one buffer.
            reset();
            samples_ = static_cast<Sample*>(detail::sceneArena().allocate(unsigned(size * sizeof(Sample))));
            if (!samples_) return fail("Cannot reserve interpolation history");
            capacity_ = unsigned(size);
        }
        count_ = unsigned(size);
        version_ = version(scenes);
        hierarchy_ = hierarchy(scenes);
        Column<&Sample::mark> marks{samples_};
        Column<&Sample::order> order{samples_};
        for (unsigned i = 0; i < count_; ++i) ::new (samples_ + i) Sample{};
        if (!Levels::hierarchyOrder(int(count_), [&](int i) { return parent(scenes,i); }, marks, order)) {
            count_ = 0;
            return fail("Invalid interpolation hierarchy");
        }
        for (unsigned i = 0; i < count_; ++i) {
            auto& sample = samples_[i];
            sample.parent = Index(parent(scenes,i));
            const auto* object = scenes.object(runtime,i);
            if (!object || !object->active() || !object->id()) continue;
            sample.id = object->id();
            sample.before = object->transform();
            auto& head = samples_[sample.id % count_].head;
            sample.next = head;
            head = Index(i);
        }
        return {};
    }
    void prepare(auto& runtime, auto& scenes, float alpha) {
        if (version(scenes) != version_ || hierarchy(scenes) != hierarchy_) {
            count_ = 0;
            return;
        }
        const auto size = scenes.objectCount();
        for (unsigned n = 0; n < count_; ++n) {
            const auto i = samples_[n].order;
            auto& sample = samples_[i];
            sample.visible = false;
            if (!sample.id || sample.cut) continue;
            const auto* object = i < size ? scenes.object(runtime,i) : nullptr;
            if (!object || !object->active() || object->id() != sample.id || Index(parent(scenes,i)) != sample.parent) {
                sample.cut = true;
                continue;
            }
            if (!(alpha < 1)) continue;
            const auto& end = object->transform();
            if constexpr (requires { scenes.parent(i); }) if (sample.parent != none) {
                const auto& p = samples_[sample.parent];
                if (!p.visible) continue;
                if (!p.translated || distance_ > 0) {
                    // Rebase the endpoints into the same parent pose before
                    // blending. Rigid attachments follow a rotating arm's arc.
                    auto from = sample.before, to = end;
                    const auto& current = scenes.object(runtime,sample.parent)->transform();
                    Levels::follow(from, p.before, p.display);
                    Levels::follow(to, current, p.display);
                    if (jumped(from.position, to.position)) { sample.cut = true; continue; }
                    sample.translated = false;
                    sample.display = blend(from, to, alpha, false);
                    sample.visible = true;
                    continue;
                }
            }
            if (jumped(sample.before.position, end.position)) { sample.cut = true; continue; }
            sample.translated = same(sample.before.rotation,end.rotation) && same(sample.before.scale,end.scale);
            sample.display = blend(sample.before, end, alpha, sample.translated);
            sample.visible = true;
        }
    }
    const Transform& pose(Id id, const Transform& current) const noexcept {
        if (const auto* display = visual(id)) return *display;
        return current;
    }
};
}
