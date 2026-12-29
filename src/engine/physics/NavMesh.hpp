#pragma once

#include <Alpha/Engine/PhysicsQueries.hpp>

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
};

struct NavPath {
    enum class Status { Ready, Outside, Blocked, NeedScratch, NeedWaypoints };
    Status status{};
    unsigned size{};
    explicit operator bool() const { return status == Status::Ready; }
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
};
using NavObstacles = NavObstaclePolicy<Queries3D>;
using IndexedNavObstacles = NavObstaclePolicy<IndexedQueries3D>;

class NavMesh {
    std::span<const NavTriangle> cells_;
    static constexpr unsigned none = NavTriangle::none;

  public:
    explicit NavMesh(std::span<const NavTriangle> triangles) : cells_(triangles) {}
    std::size_t triangleCount() const noexcept { return cells_.size(); }
    bool ground(Vec3 position, float reach, float& height) const {
        const auto cell = locate(position, reach);
        return cell != none && cells_[cell].sample(position, height);
    }
    unsigned locate(Vec3 position, float tolerance = .5f) const {
        unsigned result = none;
        for (unsigned i = 0; i < cells_.size(); ++i) {
            float y;
            if (cells_[i].sample(position, y) && std::abs(y - position.y) <= tolerance) {
                result = i;
                tolerance = std::abs(y - position.y);
                if (tolerance == 0) break;
            }
        }
        return result;
    }
    // A* over triangle centres with a waypoint at each shared edge. This
    // keeps every segment in one triangle, even on a non-convex mesh.
    template <class Clear>
    NavPath findPath(Vec3 start, Vec3 goal, std::span<NavVisit> visits, std::span<Vec3> path, Clear clear) const {
        using Status = NavPath::Status;
        using namespace query;
        const unsigned first = locate(start), last = locate(goal);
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
            for (unsigned side = 0; side < 3; ++side) {
                unsigned next = cell.adjacent[side];
                if (next >= cells_.size() || visits[next].closed) continue;
                const auto a = pointAt(current), portal = cell.portal(side), b = pointAt(next);
                const float cost = node.cost + length(sub(a, portal)) + length(sub(b, portal));
                auto& neighbor = visits[next];
                if (neighbor.parent != none && neighbor.cost <= cost) continue;
                if (!clear(a, portal) || !clear(portal, b)) continue;
                neighbor = {cost, cost + length(sub(goal, b)), current, false};
            }
        }
        unsigned count = 2;
        for (auto n = last; n != first; n = visits[n].parent) count += visits[n].parent == first ? 1 : 2;
        if (path.size() < count) return {Status::NeedWaypoints, count};
        unsigned index = count;
        path[--index] = goal;
        for (auto n = last; n != first; n = visits[n].parent) {
            const auto parent = visits[n].parent;
            for (unsigned side = 0; side < 3; ++side)
                if (cells_[parent].adjacent[side] == n) {
                    path[--index] = cells_[parent].portal(side);
                    break;
                }
            if (parent != first) path[--index] = pointAt(parent);
        }
        path[0] = start;
        return {Status::Ready, count};
    }
    NavPath findPath(Vec3 start, Vec3 goal, std::span<NavVisit> visits, std::span<Vec3> path) const {
        return findPath(start, goal, visits, path, [](Vec3, Vec3) { return true; });
    }
    // Return a safe local displacement or zero (then replan). A move must
    // stay inside the current triangle or cross one shared edge.
    template<class World = Queries3D>
    Vec3 steer(Vec3 start, Vec3 desired, const NavObstaclePolicy<World>& obstacles) const {
        using namespace query;
        const auto from = locate(start);
        if (from == none) return {};
        constexpr float c = .70710678f;
        for (auto angle : {Point2D{1, 0}, Point2D{c, c}, Point2D{c, -c}, Point2D{0, 1}, Point2D{0, -1}}) {
            auto end = add(start, {desired.x * angle.x - desired.z * angle.y, desired.y,
                                   desired.z * angle.x + desired.x * angle.y});
            const auto to = locate(end);
            if (to == none) continue;
            float height;
            if (!cells_[to].sample(end, height)) continue;
            end.y = height;
            if (to != from) {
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
} // namespace Alpha::Engine::Physics
