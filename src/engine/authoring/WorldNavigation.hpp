#pragma once

#include <Alpha/Engine/WorldChunk.hpp>
#include <algorithm>
#include <cmath>
#include <queue>
#include <string>
#include <vector>

namespace Alpha::Engine::Authoring {
struct WorldTile {
    int x{}, z{};
    unsigned level{};
    bool operator==(const WorldTile&) const = default;
    auto operator<=>(const WorldTile&) const = default;
    static int divide(int n, int d) { return n / d - (n % d < 0); }
    WorldTile chunk(unsigned n) const { return {divide(x, int(n)), divide(z, int(n))}; }
};
struct WorldPoint {
    static constexpr float automatic = -1.e20f;
    float x{}, z{}, y{automatic};
    bool operator==(const WorldPoint&) const = default;
};
struct WorldGrid {
    static constexpr float absent = -1.e20f;
    WorldTile begin{}, end{}; // end is exclusive
    float pitch{}, step{};
    std::vector<float> heights;
    // Offsets are omitted on single-surface maps. Index zero is the top floor.
    std::vector<int> offsets;
    unsigned maxLayers{1};
    int width() const { return end.x - begin.x; }
    bool contains(WorldTile t) const { return t.x >= begin.x && t.z >= begin.z && t.x < end.x && t.z < end.z; }
    int column(WorldTile t) const { return (t.z - begin.z) * width() + t.x - begin.x; }
    int first(int col) const { return offsets.empty() ? col : offsets[col]; }
    int index(WorldTile t) const { return first(column(t)) + int(t.level); }
    unsigned layers(WorldTile t) const {
        if (!contains(t)) return 0;
        const int col = column(t);
        return unsigned(first(col + 1) - first(col));
    }
    WorldTile tile(int i) const {
        const int col =
            offsets.empty() ? i : int(std::upper_bound(offsets.begin(), offsets.end(), i) - offsets.begin()) - 1;
        return {begin.x + col % width(), begin.z + col / width(), unsigned(i - first(col))};
    }
    WorldTile nearest(WorldTile t, float y, float tolerance) const {
        if (!contains(t)) return end;
        const int col = column(t);
        const auto start = first(col);
        const int i = offsets.empty()
                          ? start
                          : int(Navigation::nearest(start, first(col + 1), y, [&](unsigned j) { return heights[j]; }));
        if (heights[i] == absent || !(std::abs(heights[i] - y) <= tolerance)) return end;
        t.level = unsigned(i - start);
        return t;
    }
    WorldTile neighbor(WorldTile from, WorldTile to) const {
        auto n = nearest(to, heights[index(from)], step);
        if (n == end || (!offsets.empty() && nearest(from, heights[index(n)], step) != from)) return end;
        return n;
    }
    WorldTile at(WorldPoint p) const {
        if (!(pitch >= .01f && std::abs(p.x) <= 1.e7f && std::abs(p.z) <= 1.e7f)) return end;
        WorldTile t{int(std::floor(p.x / pitch)), int(std::floor(p.z / pitch))};
        return p.y == WorldPoint::automatic ? t : nearest(t, p.y, std::max(.001f, step));
    }
    WorldPoint center(WorldTile t) const { return {(t.x + .5f) * pitch, (t.z + .5f) * pitch}; }
    bool walkable(WorldTile t) const { return t.level < layers(t) && heights[index(t)] != absent; }
    Vec3 position(WorldTile t, bool flat) const {
        const auto p = center(t);
        return flat ? Vec3{p.x, p.z, 0} : Vec3{p.x, heights[index(t)], p.z};
    }
};

// Rasterized floor slabs and walls share a vertical sweep. A wall above a
// bridge cannot erase a path underneath, or vice versa. This storage only
// lives while baking, never in a running game.
class WorldSurfaces {
    struct Span {
        int column;
        float top, bottom;
        bool floor;
    };
    std::vector<Span> spans_;

  public:
    void add(int column, float top, float bottom, bool floor) { spans_.push_back({column, top, bottom, floor}); }
    bool resolve(WorldGrid& grid, int count, float height, int limit) {
        std::ranges::sort(spans_, [](const Span& a, const Span& b) {
            if (a.column != b.column) return a.column < b.column;
            if (a.top != b.top) return a.top > b.top;
            return a.floor > b.floor;
        });
        grid.heights.reserve(count);
        auto it = spans_.begin();
        for (int col = 0; col < count; ++col) {
            const int start = int(grid.heights.size());
            float ceiling = 1.e20f;
            while (it != spans_.end() && it->column == col) {
                if (it->floor && ceiling - it->top >= height) grid.heights.push_back(it->top);
                ceiling = std::min(ceiling, it->bottom);
                ++it;
            }
            if (int(grid.heights.size()) == start) grid.heights.push_back(WorldGrid::absent);
            if (int(grid.heights.size()) > limit) return false;
            const unsigned layers = unsigned(grid.heights.size()) - start;
            if (layers > grid.maxLayers) {
                grid.maxLayers = layers;
                if (grid.offsets.empty()) {
                    grid.offsets.reserve(count + 1);
                    for (int i = 0; i <= col; ++i)
                        grid.offsets.push_back(i);
                }
            }
            if (!grid.offsets.empty()) grid.offsets.push_back(int(grid.heights.size()));
        }
        return true;
    }
};

struct WorldRoute {
    std::vector<WorldPoint> points;
    bool closed{};
    bool operator==(const WorldRoute&) const = default;
};

// Search the same four portals per cell as WorldChunk::triangle. During baking
// all neighbouring chunks are available, so a route can cross seams.
struct WorldRouter {
    static Result<std::vector<WorldTile>> find(const WorldGrid& grid, const WorldRoute& route) {
        return find(grid, route, [](Vec3, Vec3) { return true; });
    }
    static Result<std::vector<WorldTile>> find(const WorldGrid& grid, const WorldRoute& route, auto clear) {
        std::vector<WorldTile> path;
        if (route.points.empty()) return path;
        if (route.points.size() > 128) return fail("At most 128 waypoints per route");
        const auto start = grid.at(route.points.front());
        if (!grid.walkable(start)) return fail("Waypoint 1 is outside the walkable area");
        path.push_back(start);
        if (route.points.size() == 1) return path;
        struct Visit {
            int cost{-1}, parent{}, stamp{};
        };
        struct Node {
            int estimate, cost, index;
            bool operator<(const Node& b) const {
                if (estimate != b.estimate) return estimate > b.estimate;
                if (cost != b.cost) return cost < b.cost;
                return index > b.index;
            }
        };
        std::vector<Visit> nodes(grid.heights.size());
        unsigned work = 0;
        const int count = int(route.points.size());
        for (int leg = 1; leg < count + int(route.closed); ++leg) {
            const auto goal = grid.at(route.points[leg % count]);
            const auto point = std::to_string(leg % count + 1);
            if (!grid.walkable(goal)) return fail("Waypoint " + point + " is outside the walkable area");
            const int from = grid.index(path.back()), to = grid.index(goal);
            if (from == to) continue;
            std::priority_queue<Node> queue;
            queue.push({0, 0, from});
            nodes[from] = {0, -1, leg};
            while (!queue.empty()) {
                if (++work > 2000000) return fail("Route is too complex");
                const auto current = queue.top();
                queue.pop();
                if (current.index == to) break;
                if (current.cost != nodes[current.index].cost) continue;
                const auto pos = grid.tile(current.index);
                for (auto n : {WorldTile{pos.x - 1, pos.z}, WorldTile{pos.x + 1, pos.z}, WorldTile{pos.x, pos.z - 1},
                               WorldTile{pos.x, pos.z + 1}}) {
                    n = grid.neighbor(pos, n);
                    if (n == grid.end) continue;
                    const int k = grid.index(n);
                    const int cost = current.cost + 1;
                    if (nodes[k].stamp == leg && nodes[k].cost <= cost) continue;
                    if (!clear(grid.position(pos, false), grid.position(n, false))) continue;
                    nodes[k] = {cost, current.index, leg};
                    queue.push({cost + std::abs(n.x - goal.x) + std::abs(n.z - goal.z), cost, k});
                }
            }
            if (nodes[to].stamp != leg) return fail("No walkable route to waypoint " + point);
            if (path.size() + nodes[to].cost > 100000) return fail("Route is too long");
            auto begin = path.size();
            for (int k = to; k != from; k = nodes[k].parent)
                path.push_back(grid.tile(k));
            std::reverse(path.begin() + begin, path.end());
        }
        return path;
    }
    // Preserve turns, step changes and endpoints. Straight runs cost two vertices.
    static std::vector<Vec3> corners(const WorldGrid& grid, std::span<const WorldTile> path, bool flat) {
        std::vector<Vec3> points;
        for (unsigned i = 0; i < path.size(); ++i) {
            if (i && i + 1 < path.size()) {
                auto a = path[i - 1], b = path[i], c = path[i + 1];
                if (a.x + c.x == 2 * b.x && a.z + c.z == 2 * b.z &&
                    grid.heights[grid.index(a)] + grid.heights[grid.index(c)] == 2 * grid.heights[grid.index(b)])
                    continue;
            }
            points.push_back(grid.position(path[i], flat));
        }
        return points;
    }
};

} // namespace Alpha::Engine::Authoring
