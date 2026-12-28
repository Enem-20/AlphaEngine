#pragma once

#include <Alpha/Engine/WorldChunk.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <queue>
#include <string>
#include <vector>

namespace Alpha::Engine::Authoring {
enum class WalkRole { Auto, Floor, Wall, Ignore };
enum class Residency { Auto, Always, Stream };
struct WorldObject {
    unsigned id{}, parent{};
    std::string name;
    Transform pose{}; // Navigation coordinates: Y up, XZ ground plane, full dimensions.
    WalkRole role{WalkRole::Ignore};
    bool fixed{}, persistent{}, focus{}, sphere{}, capsule{};
    Vec3 halfBounds() const {
        Levels::Basis b(pose.rotation);
        auto extent = [&](float a, float c, float d) {
            return .5f * (std::abs(a * pose.scale.x) + std::abs(c * pose.scale.y) + std::abs(d * pose.scale.z));
        };
        return {extent(b.right.x, b.up.x, b.back.x), extent(b.right.y, b.up.y, b.back.y),
                extent(b.right.z, b.up.z, b.back.z)};
    }
};
struct WorldSource {
    std::string name;
    bool flat{};
    int width{}, height{};
    std::vector<WorldObject> objects;
};
struct WorldRule {
    WalkRole role{};
    Residency residency{};
    bool operator==(const WorldRule&) const = default;
};
struct WorldSettings {
    float pitch{.5f}, radius{.25f}, height{1.8f}, step{.35f}, slope{45}, margin{1};
    unsigned side{16}, budget{32768};
    std::map<unsigned, WorldRule> rules;
    unsigned ram{64u << 20}, vram{64u << 20}, psRam{128u << 10}, psVram{256u << 10};
    bool operator==(const WorldSettings&) const = default;
    bool valid() const {
        for (auto n : {ram, vram, psRam, psVram})
            if (!n || n > 0x40000000u) return false;
        if (psRam > (2u << 20) || psVram > (1u << 20)) return false;
        return pitch >= .01f && pitch <= 10000 && radius >= 0 && radius <= 10000 && height >= .01f && height <= 10000 &&
               step >= 0 && step <= 10000 && slope >= 0 && slope <= 85 && margin >= 0 && margin <= 100000 &&
               side >= 2 && side <= 256 && budget >= 64 && budget <= 0x40000000;
    }
    static WorldSettings canvas() {
        return {.pitch = 8, .radius = 2, .height = 1, .step = 0, .slope = 0, .margin = 16};
    }
};

struct WorldTile {
    int x{}, z{};
    bool operator==(const WorldTile&) const = default;
    auto operator<=>(const WorldTile&) const = default;
    static int divide(int n, int d) { return n / d - (n % d < 0); }
    WorldTile chunk(unsigned n) const { return {divide(x, int(n)), divide(z, int(n))}; }
};
struct WorldPoint {
    float x{}, z{};
    bool operator==(const WorldPoint&) const = default;
};
struct WorldGrid {
    static constexpr float absent = -1.e20f;
    WorldTile begin{}, end{}; // end is exclusive
    float pitch{}, step{};
    std::vector<float> heights;
    int width() const { return end.x - begin.x; }
    bool contains(WorldTile t) const { return t.x >= begin.x && t.z >= begin.z && t.x < end.x && t.z < end.z; }
    int index(WorldTile t) const { return (t.z - begin.z) * width() + t.x - begin.x; }
    WorldTile tile(int i) const { return {begin.x + i % width(), begin.z + i / width()}; }
    WorldTile at(WorldPoint p) const {
        if (!(pitch >= .01f && std::abs(p.x) <= 1.e7f && std::abs(p.z) <= 1.e7f)) return end;
        return {int(std::floor(p.x / pitch)), int(std::floor(p.z / pitch))};
    }
    WorldPoint center(WorldTile t) const { return {(t.x + .5f) * pitch, (t.z + .5f) * pitch}; }
    bool walkable(WorldTile t) const { return contains(t) && heights[index(t)] != absent; }
    Vec3 position(WorldTile t, bool flat) const {
        const auto p = center(t);
        return flat ? Vec3{p.x, p.z, 0} : Vec3{p.x, heights[index(t)], p.z};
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
                    if (!grid.walkable(n)) continue;
                    const int k = grid.index(n);
                    if (std::abs(grid.heights[current.index] - grid.heights[k]) > grid.step) continue;
                    const int cost = current.cost + 1;
                    if (nodes[k].stamp == leg && nodes[k].cost <= cost) continue;
                    nodes[k] = {cost, current.index, leg};
                    queue.push({cost + std::abs(n.x - goal.x) + std::abs(n.z - goal.z), cost, k});
                }
            }
            if (nodes[to].stamp != leg) return fail("No walkable route to waypoint " + point);
            if (path.size() + nodes[to].cost > 100000) return fail("Route is too long");
            auto begin = path.size();
            for (int k = to; k != from; k = nodes[k].parent) path.push_back(grid.tile(k));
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

struct WorldRegionData {
    WorldTile tile{};
    Vec3 center{};
    float load{}, keep{};
    std::vector<unsigned> objects;
    struct Cell {
        unsigned key;
        float y;
    };
    std::vector<Cell> cells;
    unsigned bytes() const {
        return WorldChunk::headerBytes + unsigned(objects.size()) * 4 + unsigned(cells.size()) * 8;
    }
    unsigned upperBytes(bool disc) const {
        // An archive file may start at any offset in the first CD payload.
        return disc ? ((bytes() + 2043 + 2043) / 2044) * 2048 : bytes();
    }
    std::string encode(unsigned index, const WorldSettings& settings) const {
        std::string result;
        result.reserve(bytes());
        auto write = [&](unsigned value) {
            for (unsigned shift = 0; shift < 32; shift += 8) result.push_back(char(value >> shift));
        };
        write(WorldChunk::magic);
        write(unsigned(tile.x));
        write(unsigned(tile.z));
        write(settings.side);
        write(std::bit_cast<unsigned>(settings.pitch));
        write(std::bit_cast<unsigned>(settings.step));
        write(unsigned(objects.size()));
        write(unsigned(cells.size()));
        write(index);
        for (auto id : objects) write(id);
        for (auto cell : cells) {
            write(cell.key);
            write(std::bit_cast<unsigned>(cell.y));
        }
        return result;
    }
};
struct WorldBudget {
    unsigned index{}, largest{}, peak{}, budget{};
    bool fitsOne() const { return index + largest <= budget; }
    bool fitsPeak() const { return peak <= budget; }
};
struct WorldBake {
    WorldGrid grid;
    unsigned focusId{}, walkable{}, managed{};
    Vec3 fallback{};
    std::vector<WorldRegionData> regions;
    WorldBudget forecast(unsigned budget, bool disc) const {
        WorldBudget report{.index = unsigned(regions.size()) * (disc ? 12u : 4u), .budget = budget};
        std::array<unsigned, 4> largest{};
        for (const auto& region : regions) {
            auto value = region.upperBytes(disc);
            for (auto& slot : largest)
                if (value > slot) std::swap(value, slot);
        }
        report.largest = largest.front();
        report.peak = report.index;
        for (auto n : largest) report.peak += n;
        return report;
    }
};

class WorldBuilder {
    struct Feature {
        const WorldObject* object{};
        Vec3 half{};
        WalkRole role{};
        WorldRule rule{};
        unsigned root{};
    };
    static constexpr int limit = 262144;
    static bool finite(Vec3 v) {
        return std::abs(v.x) <= 1000000 && std::abs(v.y) <= 1000000 && std::abs(v.z) <= 1000000;
    }
    static Result<WorldGrid> raster(const WorldSource& source, const WorldSettings& s,
                                    const std::vector<Feature>& features) {
        bool floor = false;
        float x0 = 1.e10f, z0 = x0, x1 = -x0, z1 = -x0;
        auto include = [&](Vec3 p, Vec3 h) {
            x0 = std::min(x0, p.x - h.x);
            x1 = std::max(x1, p.x + h.x);
            z0 = std::min(z0, p.z - h.z);
            z1 = std::max(z1, p.z + h.z);
        };
        if (source.flat) {
            x0 = z0 = 0;
            x1 = float(source.width);
            z1 = float(source.height);
        }
        for (const auto& f : features)
            if (f.role == WalkRole::Floor) {
                floor = true;
                if (!source.flat) include(f.object->pose.position, f.half);
            }
        if (!floor && !source.flat) {
            for (const auto& f : features) include(f.object->pose.position, f.half);
            if (features.empty()) include({}, {4, 0, 4});
            x0 -= 2 * s.pitch;
            x1 += 2 * s.pitch;
            z0 -= 2 * s.pitch;
            z1 += 2 * s.pitch;
        }
        if (!(x1 > x0 && z1 > z0 && x1 - x0 <= limit * s.pitch && z1 - z0 <= limit * s.pitch &&
              std::max({std::abs(x0), std::abs(x1), std::abs(z0), std::abs(z1)}) <= std::min(1.e7f, 4.e6f * s.pitch)))
            return fail("Invalid map bounds. Increase Cell");
        WorldGrid grid{.pitch = s.pitch, .step = s.step};
        grid.begin = grid.at({x0, z0});
        grid.end = {int(std::ceil(x1 / s.pitch)), int(std::ceil(z1 / s.pitch))};
        const auto count = static_cast<long long>(grid.width()) * (grid.end.z - grid.begin.z);
        if (count <= 0 || count > limit) return fail("Map exceeds 262144 cells. Increase Cell");
        grid.heights.resize(count, floor ? WorldGrid::absent : 0);
        const float slopeY = std::cos(s.slope * Levels::Basis::rad);
        unsigned work{};
        for (auto pass : {WalkRole::Floor, WalkRole::Wall})
            for (const auto& f : features) {
                if (f.role != pass) continue;
                const auto& pose = f.object->pose;
                const auto p = pose.position, h = f.half;
                const auto ext = Physics::query::mul(pose.scale, .5f);
                Levels::Basis basis(pose.rotation);
                const bool ground = pass == WalkRole::Floor;
                if (ground && basis.up.y < slopeY) continue;
                const float expand = ground ? 0 : s.radius;
                auto start = grid.at({p.x - h.x - expand, p.z - h.z - expand});
                auto last = grid.at({p.x + h.x + expand, p.z + h.z + expand});
                start.x = std::max(start.x, grid.begin.x);
                start.z = std::max(start.z, grid.begin.z);
                last.x = std::min(last.x, grid.end.x - 1);
                last.z = std::min(last.z, grid.end.z - 1);
                if (start.x > last.x || start.z > last.z) continue;
                work += unsigned((last.x - start.x + 1) * (last.z - start.z + 1));
                if (work > 8'000'000) return fail("Too many overlapping surfaces. Increase Cell");
                const auto extent = [&](Vec3 axis) { return .5f * s.pitch * (std::abs(axis.x) + std::abs(axis.z)); };
                for (int z = start.z; z <= last.z; ++z)
                    for (int x = start.x; x <= last.x; ++x) {
                        auto& height = grid.heights[grid.index({x, z})];
                        auto point = grid.center({x, z});
                        const float dx = point.x - p.x, dz = point.z - p.z;
                        if (ground) {
                            const float y = (ext.y - basis.up.x * dx - basis.up.z * dz) / basis.up.y;
                            const auto local = basis.local({dx, y, dz});
                            if (std::abs(local.x) <= ext.x && std::abs(local.z) <= ext.z)
                                height = std::max(height, source.flat ? 0.f : p.y + y);
                        } else if (height != WorldGrid::absent &&
                                   (source.flat || (p.y + h.y > height + .0001f && p.y - h.y < height + s.height))) {
                            if (std::abs(basis.up.y) > .9999f) {
                                const auto local = basis.local({dx, 0, dz});
                                const float gapX = std::abs(local.x) - extent(basis.right);
                                const float gapZ = std::abs(local.z) - extent(basis.back);
                                if (f.object->sphere || f.object->capsule) {
                                    const float r =
                                        source.flat ? std::min(ext.x, ext.z) : std::min({ext.x, ext.y, ext.z});
                                    const float u =
                                        std::max(0.f, gapX - (source.flat && !f.object->sphere ? ext.x - r : 0.f));
                                    const float v =
                                        std::max(0.f, gapZ - (source.flat && !f.object->sphere ? ext.z - r : 0.f));
                                    if (u * u + v * v >= (r + s.radius) * (r + s.radius)) continue;
                                } else if (gapX >= ext.x + s.radius || gapZ >= ext.z + s.radius)
                                    continue;
                            }
                            height = WorldGrid::absent;
                        }
                    }
            }
        return grid;
    }

  public:
    static Result<WorldBake> bake(const WorldSource& source, const WorldSettings& s) {
        if (!s.valid() || source.objects.size() > limit) return fail("Invalid world settings or object count");
        std::vector<Feature> features;
        std::map<unsigned, unsigned> byId;
        WorldBake output;
        for (const auto& o : source.objects) {
            if (!o.id || o.id > 0x7fffffff || !byId.emplace(o.id, unsigned(features.size())).second)
                return fail("Invalid or duplicate scene ID");
            if (!finite(o.pose.position) || !finite(o.pose.scale) || !finite(o.pose.rotation) || o.pose.scale.x < 0 ||
                o.pose.scale.y < 0 || o.pose.scale.z < 0)
                return fail("Invalid scene geometry");
            auto it = s.rules.find(o.id);
            const WorldRule rule = it != s.rules.end() ? it->second : WorldRule{};
            const auto role = rule.role != WalkRole::Auto ? rule.role : o.role;
            features.push_back({&o, o.halfBounds(), role, rule});
            if (o.focus && !output.focusId) output.focusId = o.id;
        }
        auto built = raster(source, s, features);
        if (!built) return fail(built.error());
        output.grid = std::move(*built);
        const auto& grid = output.grid;
        const float width = s.side * s.pitch;
        output.fallback = {.5f * (grid.begin.x + grid.end.x) * s.pitch, 0, .5f * (grid.begin.z + grid.end.z) * s.pitch};
        if (source.flat) output.fallback = {.5f * source.width, .5f * source.height, 0};

        std::map<WorldTile, WorldRegionData> chunks;
        double total{};
        for (int i = 0; i < int(grid.heights.size()); ++i) {
            if (grid.heights[i] == WorldGrid::absent) continue;
            auto t = grid.tile(i), key = t.chunk(s.side);
            const auto cell = unsigned(t.x - key.x * int(s.side)) + unsigned(t.z - key.z * int(s.side)) * s.side;
            chunks[key].cells.push_back({cell, grid.heights[i]});
            total += grid.heights[i];
            ++output.walkable;
        }
        if (!source.flat && output.walkable) output.fallback.y = float(total / output.walkable);

        // Parent and child must activate together. Keep any branch with a camera
        // or dynamic actor resident. Ownership is unique, including at seams.
        std::vector<unsigned> stack;
        std::vector<bool> pinned(features.size());
        for (unsigned i = 0; i < features.size(); ++i) {
            stack.clear();
            unsigned index = i;
            while (!features[index].root) {
                features[index].root = ~0u;
                stack.push_back(index);
                auto parent = features[index].object->parent;
                if (!parent) {
                    features[index].root = index + 1;
                    break;
                }
                auto it = byId.find(parent);
                if (it == byId.end()) return fail("Missing world parent");
                index = it->second;
            }
            unsigned root = features[index].root;
            if (root == ~0u) return fail("Cyclic world hierarchy");
            for (unsigned n : stack) features[n].root = root;
            const auto& f = features[i];
            if (f.object->persistent || f.object->focus || f.rule.residency == Residency::Always ||
                (f.rule.residency == Residency::Auto && f.role == WalkRole::Floor))
                pinned[root - 1] = true;
        }
        for (const auto& f : features) {
            if (pinned[f.root - 1]) continue;
            auto root = features[f.root - 1].object->pose.position;
            auto tile = grid.at({root.x, root.z}).chunk(s.side);
            auto& chunk = chunks[tile];
            chunk.objects.push_back(f.object->id);
            auto p = f.object->pose.position;
            const float dx = std::abs(p.x - (tile.x + .5f) * width) + f.half.x;
            const float dz = std::abs(p.z - (tile.z + .5f) * width) + f.half.z;
            chunk.load = std::max(chunk.load, std::hypot(dx, dz));
            ++output.managed;
        }
        if (chunks.empty()) return fail("No walkable area or streamable objects");
        if (chunks.size() > 2048) return fail("Too many chunks. Increase Chunk or Cell");
        for (auto& [tile, chunk] : chunks) {
            chunk.tile = tile;
            std::ranges::sort(chunk.objects);
            float x = (tile.x + .5f) * width, z = (tile.z + .5f) * width;
            double sum = 0;
            for (auto cell : chunk.cells) sum += cell.y;
            const float y = chunk.cells.empty() ? output.fallback.y : float(sum / chunk.cells.size());
            chunk.center = source.flat ? Vec3{x, z, 0} : Vec3{x, y, z};
            float rise = 0;
            for (auto cell : chunk.cells) rise = std::max(rise, std::abs(cell.y - y));
            chunk.load = std::hypot(std::max(chunk.load, width * .7071068f), rise) + s.margin;
            chunk.keep = chunk.load + std::max(s.margin, s.pitch);
            output.regions.push_back(std::move(chunk));
        }
        return output;
    }
};
} // namespace Alpha::Engine::Authoring
