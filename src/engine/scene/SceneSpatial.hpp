#pragma once

#include <Alpha/Engine/Basis.hpp>
#include <Alpha/Engine/Camera3D.hpp>
#include <Alpha/Engine/SpatialIndex.hpp>

namespace Alpha::Engine {

// Pass to SpatialView::queryIf with the part of the world of interest.
// Plane tests are conservative for both BVH branches and individual boxes.
class CameraFrustum {
    Vec3 eye_, back_, sides_[4]{};
    float depth_{};

  public:
    CameraFrustum(const Transform& camera, Camera3D lens, float aspect, float depth) : eye_(camera.position) {
        if (!Camera3D::validFov(lens.verticalFov) || !(aspect > 0)) return;
        const Levels::Basis basis(camera.rotation);
        const float angle = lens.verticalFov * (.5f * Levels::Basis::rad);
        const float vertical = std::sin(angle) / std::cos(angle), horizontal = vertical * aspect;
        back_ = basis.back;
        sides_[0] = basis.shift({}, 1, 0, -horizontal);
        sides_[1] = basis.shift({}, -1, 0, -horizontal);
        sides_[2] = basis.shift({}, 0, 1, -vertical);
        sides_[3] = basis.shift({}, 0, -1, -vertical);
        depth_ = depth;
    }
    bool operator()(const SpatialBounds& bounds) const {
        if (!(depth_ > 0)) return false;
        auto support = [&](Vec3 n) {
            auto extent = [](float d, float lo, float hi, float eye) { return d * ((d < 0 ? lo : hi) - eye); };
            return extent(n.x, bounds.min.x, bounds.max.x, eye_.x) + extent(n.y, bounds.min.y, bounds.max.y, eye_.y) +
                   extent(n.z, bounds.min.z, bounds.max.z, eye_.z);
        };
        const float distance = support({-back_.x, -back_.y, -back_.z});
        const float bias = 1.e-5f * (1 + std::abs(distance));
        if (distance < -bias || support(back_) < -depth_ - bias) return false;
        for (auto side : sides_)
            if (support(side) < -bias) return false;
        return true;
    }
};

// The caller supplies the world-space shape and mobility policy. A snapshot
// never retains a pointer to an object across an unload or a scene change.
struct SceneProxy {
    SpatialBounds bounds;
    unsigned layer{~0u};
    bool dynamic{};
};

namespace spatial {
// Incremental companion to SpatialIndex::build for dense ECS slots. No
// temporary arrays. lookup[0,count) maps object -> entry. The other half
// stores BVH parents below fixed and grid backlinks above it. During a
// build size remains zero so an external view cannot observe partial nodes.
class SceneBuild {
    enum class Phase { Empty, Capture, Keys, Order, Split, Join, Grid, Ready };
    Data& data_;
    Phase phase_{Phase::Empty};
    unsigned count_{}, cursor_{};
    SpatialBounds extent_{};
    Vec3 scale_{};

    // Spread ten quantised coordinate bits into the x/y/z Morton lanes.
    static unsigned lane(float x, float low, float scale) {
        if (!scale) return 0;
        unsigned bits = unsigned(std::clamp((x - low) * scale, 0.f, 1023.f));
        bits = (bits | bits << 16) & 0x030000ffu;
        bits = (bits | bits << 8) & 0x0300f00fu;
        bits = (bits | bits << 4) & 0x030c30c3u;
        return (bits | bits << 2) & 0x09249249u;
    }
    static Vec3 center(const SpatialBounds& b) {
        return {b.min.x * .5f + b.max.x * .5f, b.min.y * .5f + b.max.y * .5f, b.min.z * .5f + b.max.z * .5f};
    }
    unsigned key(const SpatialBounds& b) const {
        const Vec3 p = center(b);
        return lane(p.x, extent_.min.x, scale_.x) | lane(p.y, extent_.min.y, scale_.y) << 1 |
               lane(p.z, extent_.min.z, scale_.z) << 2;
    }
    unsigned parent(unsigned node) const { return data_.lookup[count_ + node]; }
    void open(unsigned first, unsigned end, unsigned owner) {
        cursor_ = data_.branches++;
        data_.nodes[cursor_] = {{}, first, end, 0, 0};
        data_.lookup[count_ + cursor_] = owner;
        phase_ = Phase::Split;
    }
    void leaf(unsigned at, bool bind) {
        auto& node = data_.nodes[at];
        node.bounds = data_.entries[node.first].bounds;
        node.layers = 0;
        for (auto i = node.first; i < node.end; ++i) {
            auto& item = data_.entries[i];
            if (bind) {
                data_.lookup[item.index] = i;
                item.next = at;
            }
            node.layers |= item.layer;
            node.bounds.include(item.bounds);
        }
    }
    void join(unsigned at) {
        auto& node = data_.nodes[at];
        const auto& left = data_.nodes[at + 1];
        const auto& right = data_.nodes[left.escape];
        node.bounds = left.bounds;
        node.bounds.include(right.bounds);
        node.layers = left.layers | right.layers;
    }
    void grid() {
        cursor_ = data_.fixed;
        phase_ = Phase::Grid;
        if (cursor_ == count_) publish();
    }
    void publish() {
        data_.size = count_;
        phase_ = Phase::Ready;
    }
    void close() {
        auto& node = data_.nodes[cursor_];
        node.escape = data_.branches;
        const auto owner = parent(cursor_);
        if (owner == none)
            grid();
        else if (node.end < data_.nodes[owner].end)
            open(node.end, data_.nodes[owner].end, owner);
        else {
            cursor_ = owner;
            phase_ = Phase::Join;
        }
    }
    void capture(SceneProxy proxy) {
        auto& d = data_;
        d.grid[cursor_] = none;
        const unsigned at = proxy.dynamic ? count_ - 1 - (cursor_ - d.fixed) : d.fixed++;
        d.entries[at] = {proxy.bounds, cursor_, proxy.layer, none};
        if (proxy.dynamic)
            d.lookup[cursor_] = at;
        else {
            const auto p = center(proxy.bounds);
            if (d.fixed == 1)
                extent_ = {p, p};
            else
                extent_.include({p, p});
        }
        if (++cursor_ != count_) return;
        if (d.fixed == 0)
            grid();
        else if (d.fixed <= 8)
            open(0, d.fixed, none);
        else {
            auto factor = [](float lo, float hi) {
                return hi - lo >= 1.e-20f && std::isfinite(hi - lo) ? 1023.f / (hi - lo) : 0.f;
            };
            const auto& a = extent_.min;
            const auto& b = extent_.max;
            scale_ = {factor(a.x, b.x), factor(a.y, b.y), factor(a.z, b.z)};
            cursor_ = 0;
            phase_ = Phase::Keys;
        }
    }

  public:
    explicit SceneBuild(SpatialIndex index) : data_(*index.data_) {}
    bool ready() const { return phase_ == Phase::Ready; }
    bool capturing() const { return phase_ == Phase::Capture; }
    unsigned cursor() const { return cursor_; }

    // Between work units the heap and its sorted suffix contain every
    // captured static slot exactly once. The dynamic suffix never moves.
    // No high-level ECS work is needed for a verified non-matching entry.
    bool partial(const SpatialBounds& area, auto&& accept, auto&& visit, unsigned mask) const {
        auto range = [&](unsigned first, unsigned end) {
            for (unsigned i = first; i < end; ++i) {
                const auto& item = data_.entries[i];
                if ((item.layer & mask) && area.intersects(item.bounds) && accept(item.bounds) && visit(item.index))
                    return true;
            }
            return false;
        };
        const unsigned captured = capturing() ? cursor_ : count_;
        return range(0, data_.fixed) || range(count_ - (captured - data_.fixed), count_);
    }

    bool begin(unsigned count, float cell) {
        auto& d = data_;
        d.clear();
        phase_ = Phase::Empty;
        if (count > d.entries.size() || count > d.grid.size() || !(cell > 0 && std::isfinite(cell))) return false;
        d.scale = 1.f / cell;
        if (!(d.scale > 0 && std::isfinite(d.scale))) return false;
        d.dense = true;
        cursor_ = 0;
        count_ = count;
        phase_ = count ? Phase::Capture : Phase::Ready;
        return true;
    }

    // One body, one heap operation, or one tree node per work unit.
    // The heap depth cannot exceed 30. A leaf covers at most eight slots.
    void step(SceneProxy proxy = {}) {
        auto& d = data_;
        auto* items = d.entries.data();
        auto earlier = [](const Entry& a, const Entry& b) { return a.next < b.next; };
        switch (phase_) {
        case Phase::Capture:
            capture(proxy);
            break;
        case Phase::Keys:
            items[cursor_].next = key(items[cursor_].bounds);
            std::push_heap(items, items + ++cursor_, earlier);
            if (cursor_ == d.fixed) phase_ = Phase::Order;
            break;
        case Phase::Order:
            std::pop_heap(items, items + cursor_--, earlier);
            if (cursor_ == 1) open(0, d.fixed, none);
            break;
        case Phase::Split: {
            const auto& node = d.nodes[cursor_];
            if (node.end - node.first > 8)
                open(node.first, (node.first + node.end) / 2, cursor_);
            else {
                leaf(cursor_, true);
                close();
            }
            break;
        }
        case Phase::Join:
            join(cursor_);
            close();
            break;
        case Phase::Grid:
            d.link(cursor_, count_);
            if (++cursor_ == count_) publish();
            break;
        default:
            break;
        }
    }

    // Refit one static leaf and its ancestor path or splice one grid entry.
    bool revise(unsigned i, SceneProxy proxy) {
        auto& d = data_;
        const unsigned at = d.lookup[i];
        auto& item = d.entries[at];
        // Deactivation and component removal do not change the partition.
        if (!proxy.layer) proxy = {item.bounds, 0, at >= d.fixed};
        if (proxy.dynamic != (at >= d.fixed)) return false;
        auto same = [](Vec3 a, Vec3 b) { return a.x == b.x && a.y == b.y && a.z == b.z; };
        if (item.layer == proxy.layer && same(item.bounds.min, proxy.bounds.min) &&
            same(item.bounds.max, proxy.bounds.max))
            return true;
        if (proxy.dynamic) return d.update(i, proxy.bounds, &proxy.layer);
        item.bounds = proxy.bounds;
        item.layer = proxy.layer;
        leaf(item.next, false);
        for (auto n = parent(item.next); n != none; n = parent(n))
            join(n);
        return true;
    }
};
} // namespace spatial

struct SpatialProgress {
    unsigned work{}, checked{}, count{};
    bool ready{}, failed{};
    bool current() const { return ready && checked == count; }
};

// The scene owns objects. Only slot numbers and bounds survive a frame.
// Changes to the active scene or slot count discard the unfinished index.
// Changes to components and transforms revalidate the existing mapping.
template <class Scene, class Runtime, class Describe, class... Required> class TrackedSceneSpatial {
    struct Stamp {
        unsigned scene{}, count{}, storage{};
        unsigned long long membership{};
        bool valid{true};
        bool operator==(const Stamp&) const = default;
    };
    const Scene& scene_;
    Runtime& runtime_;
    SpatialIndex index_;
    spatial::SceneBuild build_;
    [[no_unique_address]] Describe describe_;
    float cell_;
    Stamp stamp_{.valid = false};
    unsigned long long geometry_{};
    unsigned first_{}, checked_{};
    bool versioned_{};

    Stamp stamp() const {
        Stamp result{scene_.revision(), scene_.objectCount(), index_.generation()};
        if constexpr (requires { runtime_.membershipRevision(); }) {
            const auto revision = runtime_.membershipRevision();
            if constexpr (std::is_integral_v<decltype(revision)>)
                result.membership = revision;
            else if (revision)
                result.membership = *revision;
            else
                result.valid = false;
        }
        return result;
    }
    SceneProxy proxy(unsigned i, const auto* object) const {
        if (!object || !object->active()) return {{}, 0};
        if constexpr (sizeof...(Required) != 0)
            if (!(... && (object->template getComponent<Required>() != nullptr))) return {{}, 0};
        auto p = describe_(i, *object);
        if (!p.layer || !p.bounds.valid()) return {{}, 0, p.dynamic};
        return p;
    }
    bool start(Stamp next) {
        first_ = checked_ = 0;
        stamp_.valid = false;
        if (!next.valid || !build_.begin(next.count, cell_)) return false;
        stamp_ = next;
        stamp_.storage = index_.generation();
        return true;
    }
    unsigned slot(unsigned offset) const {
        const auto i = first_ + offset;
        return i < stamp_.count ? i : i - stamp_.count;
    }
    SpatialProgress advance(unsigned budget, bool versioned, unsigned long long geometry) {
        const auto next = stamp();
        if (!next.valid || !stamp_.valid || next.scene != stamp_.scene || next.count != stamp_.count ||
            next.storage != stamp_.storage) {
            if (!start(next)) return {0, 0, next.count, false, true};
        }
        if (!versioned || !versioned_ || geometry != geometry_ || next.membership != stamp_.membership) {
            // Rotate the start of validation even when the budget is smaller
            // than the scene and writes happen every frame.
            first_ = build_.ready() ? slot(checked_) : 0;
            checked_ = 0;
        }
        geometry_ = geometry;
        versioned_ = versioned;
        stamp_.membership = next.membership;
        unsigned work{};
        while (work < budget && !(build_.ready() && checked_ == stamp_.count)) {
            ++work;
            if (build_.ready()) {
                const auto i = slot(checked_);
                auto p = proxy(i, scene_.object(runtime_, i));
                if (!build_.revise(i, p)) {
                    // The old classification no longer applies. Do not spend
                    // the rest of this frame chasing rapidly changing inputs.
                    (void)start(stamp_);
                    break;
                }
                ++checked_;
            } else if (build_.capturing()) {
                const auto i = build_.cursor();
                build_.step(proxy(i, scene_.object(runtime_, i)));
                if (checked_ == i) ++checked_;
            } else
                build_.step();
        }
        return {work, checked_, stamp_.count, build_.ready(), false};
    }

  public:
    TrackedSceneSpatial(const Scene& scene, Runtime& runtime, SpatialIndex index, Describe describe, float cell)
        : scene_(scene), runtime_(runtime), index_(index), build_(index), describe_(static_cast<Describe&&>(describe)),
          cell_(cell) {}
    TrackedSceneSpatial(const TrackedSceneSpatial&) = delete;
    TrackedSceneSpatial& operator=(const TrackedSceneSpatial&) = delete;

    // Without an application change counter, unchecked slots are always
    // read from the live scene. Use a stable counter only while transforms,
    // activity, masks and descriptions remain unchanged.
    SpatialProgress advance(unsigned budget) { return advance(budget, false, 0); }
    SpatialProgress advance(unsigned budget, unsigned long long geometryRevision) {
        return advance(budget, true, geometryRevision);
    }
    bool current() const { return stamp_.valid && build_.ready() && checked_ == stamp_.count && stamp_ == stamp(); }
    [[nodiscard]] bool refresh(unsigned i) {
        if (!stamp_.valid || !build_.ready() || i >= stamp_.count || stamp_ != stamp()) return false;
        if (build_.revise(i, proxy(i, scene_.object(runtime_, i)))) return true;
        (void)start(stamp_);
        return false;
    }
    [[nodiscard]] bool eachIf(const SpatialBounds& area, auto&& accept, auto&& visit, unsigned mask = ~0u) const {
        const auto before = stamp();
        if (!before.valid || !area.valid()) return false;
        if (!mask) return true;
        const unsigned indexed = before == stamp_ ? checked_ : 0;
        auto deliver = [&](unsigned i, auto& object) {
            visit(i, object);
            return before != stamp();
        };
        auto candidate = [&](unsigned i) {
            if ((i < first_ ? i + before.count : i) - first_ >= indexed) return false;
            auto* object = scene_.object(runtime_, i);
            return object && object->active() && deliver(i, *object);
        };
        if (indexed && (build_.ready() ? index_.queryIf(area, accept, candidate, mask)
                                       : build_.partial(area, accept, candidate, mask)))
            return false;
        // Correct even before the first advance(), after a scene swap,
        // after a storage resize, and when this frame's budget ran out.
        for (unsigned offset = indexed; offset < before.count; ++offset) {
            const auto i = indexed ? slot(offset) : offset;
            auto* object = scene_.object(runtime_, i);
            const auto p = proxy(i, object);
            if ((p.layer & mask) && area.intersects(p.bounds) && accept(p.bounds) && deliver(i, *object)) return false;
        }
        return true;
    }
    [[nodiscard]] bool each(const SpatialBounds& area, auto&& visit, unsigned mask = ~0u) const {
        return eachIf(area, [](const SpatialBounds&) { return true; }, visit, mask);
    }
};

template <class Scene, class Runtime> class SceneSpatial {
    const Scene& scene_;
    Runtime& runtime_;
    SpatialIndex index_;
    unsigned revision_{}, generation_{};
    bool ready_{};

  public:
    SceneSpatial(const Scene& scene, Runtime& runtime, SpatialIndex index)
        : scene_(scene), runtime_(runtime), index_(index) {}

    template <class... Required, class Describe> auto track(Describe describe, float cellSize = 4) const {
        return TrackedSceneSpatial<Scene, Runtime, Describe, Required...>(scene_, runtime_, index_,
                                                                          static_cast<Describe&&>(describe), cellSize);
    }

    [[nodiscard]] bool rebuild(auto&& describe, float cellSize = 4) {
        revision_ = scene_.revision();
        ready_ = index_.build(
            scene_.objectCount(),
            [&](unsigned i) {
                auto* object = scene_.object(runtime_, i);
                const SceneProxy proxy = object ? describe(i, *object) : SceneProxy{{}, 0};
                return SpatialItem{proxy.bounds, i, proxy.layer, proxy.dynamic};
            },
            cellSize);
        generation_ = index_.generation();
        return current();
    }
    bool current() const {
        return ready_ && revision_ == scene_.revision() && generation_ == index_.generation() &&
               index_.size() == scene_.objectCount();
    }
    [[nodiscard]] bool refresh(unsigned i, SpatialBounds bounds, unsigned layer) {
        ready_ = current() && index_.update(i, bounds, layer);
        return ready_;
    }
    // False means stale. Rebuild before reading the new scene.
    [[nodiscard]] bool eachIf(const SpatialBounds& area, auto&& accept, auto&& visit, unsigned mask = ~0u) const {
        if (!current() || !area.valid()) return false;
        index_.queryIf(
            area, accept,
            [&](unsigned i) {
                auto* object = scene_.object(runtime_, i);
                if (object && object->active()) visit(i, *object);
                return !current();
            },
            mask);
        return current();
    }
    [[nodiscard]] bool each(const SpatialBounds& area, auto&& visit, unsigned mask = ~0u) const {
        return eachIf(area, [](const SpatialBounds&) { return true; }, visit, mask);
    }
};
} // namespace Alpha::Engine
