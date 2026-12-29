#pragma once

#include <Alpha/Engine/NavDynamic.hpp>

namespace Alpha::Engine::Physics {
struct NavTriangle {
    static constexpr unsigned none = ~0u;
    Vec3 vertices[3]{};
    unsigned adjacent[3]{none, none, none};
    Vec3 center() const { return query::mul(query::add(query::add(vertices[0], vertices[1]), vertices[2]), 1.f / 3); }
    Vec3 portal(unsigned side) const { return query::mul(query::add(vertices[side], vertices[(side + 1) % 3]), .5f); }
    float area() const {
        auto a = query::sub(vertices[1], vertices[0]), b = query::sub(vertices[2], vertices[0]);
        return a.x * b.z - a.z * b.x;
    }
    bool sample(Vec3 p, float& height) const {
        auto a = query::sub(vertices[1], vertices[0]), b = query::sub(vertices[2], vertices[0]);
        float determinant = area();
        if (std::abs(determinant) < 1.e-6f) return false;
        auto v = query::sub(p, vertices[0]);
        const float u = (v.x * b.z - v.z * b.x) / determinant, w = (a.x * v.z - a.z * v.x) / determinant;
        if (u < -.00001f || w < -.00001f || u + w > 1.00001f) return false;
        height = vertices[0].y + u * a.y + w * b.y;
        return true;
    }
};

// Construct once, or bake and persist the adjacency in an asset.
inline bool connectNavMesh(std::span<NavTriangle> triangles, float tolerance = .0001f) {
    auto same = [=](Vec3 a, Vec3 b) {
        auto d = query::sub(a, b);
        return query::dot(d, d) <= tolerance * tolerance;
    };
    for (auto& t : triangles) {
        for (auto& v : t.vertices)
            if (!std::isfinite(query::length(v))) return false;
        if (std::abs(t.area()) < 1.e-6f) return false;
        for (auto& n : t.adjacent) n = NavTriangle::none;
    }
    for (unsigned i = 0; i < triangles.size(); ++i)
        for (unsigned j = 0; j < i; ++j) {
            auto& a = triangles[i];
            auto& b = triangles[j];
            for (unsigned k = 0; k < 3; ++k)
                for (unsigned m = 0; m < 3; ++m) {
                    const auto x = a.vertices[k], y = a.vertices[(k + 1) % 3], s = b.vertices[m],
                               t = b.vertices[(m + 1) % 3];
                    if (!((same(x, t) && same(y, s)) || (same(x, s) && same(y, t)))) continue;
                    if (a.adjacent[k] != NavTriangle::none || b.adjacent[m] != NavTriangle::none) return false;
                    a.adjacent[k] = j;
                    b.adjacent[m] = i;
                }
        }
    return true;
}

struct NavVisit {
    float cost{}, estimate{};
    unsigned parent{NavTriangle::none};
    bool closed{};
    unsigned char edge{};
    unsigned short link{};
};

struct NavPath {
    enum class Status { Ready, Outside, Blocked, NeedScratch, NeedWaypoints };
    Status status{};
    unsigned size{};
    // First special traversal in the path. Finish it before replanning on
    // the far side. Adjacent triangles can also have a parallel NavLink.
    unsigned entry{NavTriangle::none}, link{NavTriangle::none};
    bool reverse{};
    explicit operator bool() const { return status == Status::Ready; }
};

struct NavBlock {
    static constexpr unsigned capacity = 32;
    SpatialBounds bounds{};
    unsigned blocked{};
};

struct NavConnection {
    NavLink link{.enabled = false};
    unsigned from{NavTriangle::none}, to{NavTriangle::none};
    bool obstructed{}, assigned{};
};

// Caller-owned buffers, no heap and no writes to a shared baked mesh. Bind
// once after replacing the source geometry. Mark both the old and the new
// bounds dirty after a move, supplying all currently active obstacles.
class NavOverlay {
    friend class NavMesh;
    std::span<const NavTriangle> cells_;
    std::span<NavBlock> blocks_;
    std::span<NavConnection> links_;
    unsigned revision_{};

    static SpatialBounds bounds(const NavTriangle& cell) {
        SpatialBounds box{cell.vertices[0], cell.vertices[0]};
        for (unsigned i = 1; i < 3; ++i) box.include({cell.vertices[i], cell.vertices[i]});
        return box;
    }
    static bool intersects(const NavTriangle& cell, const SpatialBounds& box, const SpatialBounds& obstacle) {
        // Keep cells sharing only a boundary open. The vertical interval is
        // conservative on slopes. XZ uses all five separating axes.
        if (box.min.x >= obstacle.max.x || box.max.x <= obstacle.min.x ||
            box.min.z >= obstacle.max.z || box.max.z <= obstacle.min.z ||
            box.min.y >= obstacle.max.y || box.max.y < obstacle.min.y) return false;
        for (unsigned i = 0; i < 3; ++i) {
            const auto a = cell.vertices[i];
            const auto d = query::sub(cell.vertices[(i + 1) % 3], a);
            auto side = [&](Vec3 v) { return d.x * (v.z - a.z) - d.z * (v.x - a.x); };
            const bool positive = side(cell.vertices[(i + 2) % 3]) > 0;
            Vec3 v{(d.z < 0) == positive ? obstacle.max.x : obstacle.min.x, 0,
                   (d.x > 0) == positive ? obstacle.max.z : obstacle.min.z};
            if (positive ? side(v) <= 0 : side(v) >= 0) return false;
        }
        return true;
    }
    static bool obstructed(const NavLink& link, std::span<const SpatialBounds> solids) {
        if (solids.empty()) return false;
        return !link.clear([&](Vec3 a, Vec3 b) {
            const SpatialRay ray(a, query::sub(b, a), 1);
            for (const auto& solid : solids)
                if (ray(solid)) return false;
            return true;
        });
    }

  public:
    static constexpr unsigned blockCount(unsigned count) { return count / 32 + unsigned(count % 32 != 0); }
    unsigned revision() const { return revision_; }
    bool bind(std::span<const NavTriangle> cells, std::span<NavBlock> blocks,
              std::span<NavConnection> links = {}) {
        if (cells.size() > ~0u || (!blocks.empty() && blocks.size() < blockCount(unsigned(cells.size()))) ||
            links.size() > 65535) return false;
        cells_ = cells;
        links_ = links;
        blocks_ = blocks.empty() ? blocks : blocks.first(blockCount(unsigned(cells.size())));
        for (auto& link : links_) link = {};
        if (!blocks_.empty())
            for (unsigned i = 0; i < cells.size(); ++i) {
                auto& block = blocks_[i / 32];
                if (i % 32) block.bounds.include(bounds(cells[i]));
                else block = {bounds(cells[i])};
            }
        ++revision_;
        return true;
    }
    bool setLink(unsigned index, const NavLink& link, std::span<const SpatialBounds> solids = {});
    bool removeLink(unsigned index) {
        if (index >= links_.size()) return false;
        links_[index] = {};
        ++revision_;
        return true;
    }
    // Number of triangles revisited, independent of how many changed state.
    unsigned rebuild(SpatialBounds dirty, std::span<const SpatialBounds> solids,
                     SpatialBounds* affected = nullptr) {
        if (!dirty.valid()) return 0;
        unsigned touched{};
        bool changed{};
        for (unsigned n = 0; n < blocks_.size(); ++n) {
            auto& block = blocks_[n];
            if (!block.bounds.intersects(dirty)) continue;
            const unsigned previous = block.blocked;
            for (unsigned k = 0; k < NavBlock::capacity && n * 32 + k < cells_.size(); ++k) {
                const auto& cell = cells_[n * 32 + k];
                const auto box = bounds(cell);
                if (!box.intersects(dirty)) continue;
                ++touched;
                block.blocked &= ~(1u << k);
                for (const auto& solid : solids)
                    if (intersects(cell, box, solid)) {
                        block.blocked |= 1u << k;
                        break;
                    }
                if (affected && ((previous ^ block.blocked) & (1u << k))) affected->include(box);
            }
            changed |= block.blocked != previous;
        }
        for (auto& c : links_) {
            SpatialBounds box{c.link.from, c.link.from};
            box.include({c.link.to, c.link.to});
            if (c.link.kind == NavLink::Jump) box.max.y += c.link.arc;
            if (!box.intersects(dirty)) continue;
            const bool blocked = obstructed(c.link, solids);
            if (affected && c.obstructed != blocked) affected->include(box);
            changed |= c.obstructed != blocked;
            c.obstructed = blocked;
        }
        if (changed) ++revision_;
        return touched;
    }
};

// Optional dynamic obstacle policy. Obstacle mask should exclude the walkable floor.
template<class World> struct NavObstaclePolicy {
    const World& world;
    float radius{.25f}, height{1.8f};
    QueryFilter filter{};
    bool operator()(Vec3 from, Vec3 to) const {
        auto delta = query::sub(to, from);
        from.y += height * .5f;
        return !world.capsuleCast(from, delta, radius, height, filter);
    }
    bool operator()(const NavLink& link, float start = 0, float finish = 1) const {
        return link.clear([&](Vec3 a, Vec3 b) {
            // Avoid treating a landing exactly on the destination floor as
            // an obstacle. Do not shorten the horizontal sweep.
            a.y += .001f;
            b.y += .001f;
            return (*this)(a, b);
        }, start, finish);
    }
};
using NavObstacles = NavObstaclePolicy<Queries3D>;
using IndexedNavObstacles = NavObstaclePolicy<IndexedQueries3D>;

class NavMesh {
    std::span<const NavTriangle> cells_;
    const NavOverlay* overlay_{};
    static constexpr unsigned none = NavTriangle::none;

    // A door on a shared edge owns that edge in both directions. Otherwise
    // ordinary A* and local steering could bypass a closed or one-way door.
    bool gated(unsigned a, unsigned b) const {
        for (const auto& c : links())
            if (c.link.kind == NavLink::Door &&
                ((c.from == a && c.to == b) || (c.to == a && c.from == b))) return true;
        return false;
    }

  public:
    explicit NavMesh(std::span<const NavTriangle> triangles) : cells_(triangles) {}
    explicit NavMesh(const NavOverlay& overlay) : cells_(overlay.cells_), overlay_(&overlay) {}
    std::span<const NavTriangle> triangles() const { return cells_; }
    const NavOverlay* overlay() const { return overlay_; }
    std::span<const NavConnection> links() const { return overlay_ ? overlay_->links_ : std::span<const NavConnection>{}; }
    bool walkable(unsigned i) const {
        return i < cells_.size() && (!overlay_ || overlay_->blocks_.empty() ||
               !(overlay_->blocks_[i / 32].blocked & (1u << (i % 32))));
    }
    std::size_t triangleCount() const noexcept { return cells_.size(); }
    template<bool Dynamic = true> bool ground(Vec3 position, float reach, float& height) const {
        const auto cell = locate<Dynamic>(position, reach);
        return cell != none && cells_[cell].sample(position, height);
    }
    template<bool Dynamic = true> unsigned locate(Vec3 position, float tolerance = .5f) const {
        unsigned result = none;
        for (unsigned i = 0; i < cells_.size(); ++i) {
            float y;
            if (cells_[i].sample(position, y) && std::abs(y - position.y) <= tolerance &&
                (!Dynamic || walkable(i))) {
                result = i;
                tolerance = std::abs(y - position.y);
                if (tolerance == 0) break;
            }
        }
        return result;
    }
    // A* over triangle centres with a waypoint at each shared edge. This
    // keeps every segment in one triangle, even on a non-convex mesh.
    template <class Clear, bool Dynamic = true>
    NavPath findPath(Vec3 start, Vec3 goal, std::span<NavVisit> visits, std::span<Vec3> path, Clear clear) const {
        using Status = NavPath::Status;
        using namespace query;
        const unsigned first = locate<Dynamic>(start), last = locate<Dynamic>(goal);
        if (first == none || last == none) return {Status::Outside};
        if (visits.size() < cells_.size()) return {Status::NeedScratch, unsigned(cells_.size())};
        for (unsigned i = 0; i < cells_.size(); ++i) visits[i] = {};
        const auto pointAt = [&](unsigned i) { return i == first ? start : i == last ? goal : cells_[i].center(); };
        visits[first].parent = first;
        if (first == last && !clear(start, goal)) return {Status::Blocked};
        for (;;) {
            unsigned current = none;
            for (unsigned i = 0; i < cells_.size(); ++i) {
                const auto& candidate = visits[i];
                if (candidate.closed || candidate.parent == none) continue;
                if (current == none || candidate.estimate < visits[current].estimate) current = i;
            }
            if (current == none) return {Status::Blocked};
            if (current == last) break;
            auto& node = visits[current];
            node.closed = true;
            const auto& cell = cells_[current];
            const auto a = pointAt(current);
            for (unsigned side = 0; side < 3; ++side) {
                unsigned next = cell.adjacent[side];
                if (next >= cells_.size() || visits[next].closed ||
                    (Dynamic && (!walkable(next) || gated(current, next)))) continue;
                const auto portal = cell.portal(side), b = pointAt(next);
                const float cost = node.cost + length(sub(a, portal)) + length(sub(b, portal));
                auto& neighbor = visits[next];
                if (neighbor.parent != none && neighbor.cost <= cost) continue;
                if (!clear(a, portal) || !clear(portal, b)) continue;
                neighbor = {cost, cost + length(sub(goal, b)), current, false, static_cast<unsigned char>(side)};
            }
            if constexpr (Dynamic) {
                for (const auto& c : links()) {
                    if (!c.link.enabled || c.obstructed) continue;
                    const bool reverse = c.to == current && c.link.bidirectional;
                    if (!reverse && c.from != current) continue;
                    const auto next = reverse ? c.from : c.to;
                    if (!walkable(next) || visits[next].closed) continue;
                    const auto link = c.link.oriented(reverse);
                    const auto b = pointAt(next);
                    const float cost = node.cost + length(sub(a, link.from)) + length(sub(link.to, link.from)) +
                                       length(sub(b, link.to)) + link.wait;
                    auto& neighbor = visits[next];
                    if (neighbor.parent != none && neighbor.cost <= cost) continue;
                    if (!clear(a, link.from) || !clear(link.to, b)) continue;
                    if constexpr (requires { clear(link); }) {
                        if (!clear(link)) continue;
                    } else if (!link.clear(clear)) continue;
                    neighbor = {cost, cost + length(sub(goal, b)), current, false, 3,
                                static_cast<unsigned short>(&c - links().data())};
                }
            }
        }
        unsigned count = 2;
        for (auto n = last; n != first; n = visits[n].parent) {
            count += visits[n].parent == first ? 1 : 2;
            if constexpr (Dynamic) count += visits[n].edge == 3;
        }
        if (path.size() < count) return {Status::NeedWaypoints, count};
        NavPath result{Status::Ready, count};
        unsigned index = count;
        path[--index] = goal;
        for (auto n = last; n != first; n = visits[n].parent) {
            const auto parent = visits[n].parent;
            const auto edge = visits[n].edge;
            if (edge < 3) path[--index] = cells_[parent].portal(edge);
            else if constexpr (Dynamic) {
                const auto& c = links()[visits[n].link];
                result.link = visits[n].link;
                result.reverse = c.to == parent;
                const auto link = c.link.oriented(result.reverse);
                path[--index] = link.to;
                path[--index] = link.from;
                result.entry = index;
            }
            if (parent != first) path[--index] = pointAt(parent);
        }
        path[0] = start;
        return result;
    }
    NavPath findPath(Vec3 start, Vec3 goal, std::span<NavVisit> visits, std::span<Vec3> path) const {
        return findPath(start, goal, visits, path, [](Vec3, Vec3) { return true; });
    }
    // Return a safe local displacement or zero (then replan). A move must
    // stay inside the current triangle or cross one shared edge.
    template<class World = Queries3D, bool Dynamic = true>
    Vec3 steer(Vec3 start, Vec3 desired, const NavObstaclePolicy<World>& obstacles) const {
        using namespace query;
        const auto from = locate<Dynamic>(start);
        if (from == none) return {};
        constexpr float c = .70710678f;
        for (auto angle : {Point2D{1, 0}, Point2D{c, c}, Point2D{c, -c}, Point2D{0, 1}, Point2D{0, -1}}) {
            auto end = add(start, {desired.x * angle.x - desired.z * angle.y, desired.y,
                                   desired.z * angle.x + desired.x * angle.y});
            const auto to = locate<Dynamic>(end);
            if (to == none) continue;
            float height;
            if (!cells_[to].sample(end, height)) continue;
            end.y = height;
            if (to != from) {
                if (Dynamic && gated(from, to)) continue;
                bool crosses = false;
                for (unsigned edge = 0; edge < 3; ++edge)
                    if (cells_[from].adjacent[edge] == to) {
                        auto side = [&](unsigned k) {
                            auto v = sub(cells_[from].vertices[k], start), d = sub(end, start);
                            return v.x * d.z - v.z * d.x;
                        };
                        crosses = side(edge) * side((edge + 1) % 3) <= 0;
                    }
                if (!crosses) continue;
            }
            if (obstacles(start, end)) return sub(end, start);
        }
        return {};
    }
};

inline bool NavOverlay::setLink(unsigned index, const NavLink& link, std::span<const SpatialBounds> solids) {
    if (index >= links_.size() || !link.valid()) return false;
    // Bind against the underlying geometry. A carved-out socket may become
    // reachable again later without a new link or a search on another floor.
    const NavMesh base(cells_);
    links_[index] = {link, base.locate(link.from), base.locate(link.to), obstructed(link, solids), true};
    ++revision_;
    return true;
}
} // namespace Alpha::Engine::Physics
