#pragma once

#include <Alpha/Engine/Authoring/WorldNavigation.hpp>
#include <Alpha/Engine/GameLimits.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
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
    // Optional authored walkable surface, in world space. Its box represents
    // the streaming extent only, not a horizontal navigation plane.
    std::vector<std::array<Vec3,3>> triangles;
    bool scripted{}; // Remain resident until explicitly assigned Stream.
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
// An authoring mask removes cell centres inside a half-open world-space
// rectangle. It need not create a scene object or a runtime obstacle.
struct WorldExclusion {
    float x0{}, z0{}, x1{}, z1{};
    float elevation{WorldPoint::automatic}, tolerance{};
    bool operator==(const WorldExclusion&) const = default;
    bool valid() const {
        return x0 >= -1.01e7f && x1 <= 1.01e7f && x0 < x1 &&
               z0 >= -1.01e7f && z1 <= 1.01e7f && z0 < z1 &&
               (elevation == WorldPoint::automatic ? tolerance == 0 : std::abs(elevation) <= 1.e7f) &&
               tolerance >= 0 && tolerance <= 10000;
    }
    static constexpr unsigned limit = 256;

    static Status apply(WorldGrid& grid, std::span<const WorldExclusion> areas) {
        if (areas.empty()) return {};
        if (areas.size() > limit) return fail("Too many navigation exclusions");
        std::vector<unsigned char> blocked(grid.heights.size());
        unsigned work{};
        for (const auto& area : areas) {
            if (!area.valid()) return fail("Invalid navigation exclusion");
            const auto first = grid.at({std::clamp(area.x0,-1.e7f,1.e7f),std::clamp(area.z0,-1.e7f,1.e7f)});
            const auto last = grid.at({std::clamp(area.x1,-1.e7f,1.e7f),std::clamp(area.z1,-1.e7f,1.e7f)});
            for (int z = std::max(first.z,grid.begin.z); z <= std::min(last.z,grid.end.z-1); ++z) {
                for (int x = std::max(first.x,grid.begin.x); x <= std::min(last.x,grid.end.x-1); ++x) {
                    const auto point = grid.center({x,z});
                    if (point.x < area.x0 || point.x >= area.x1 || point.z < area.z0 || point.z >= area.z1) continue;
                    const int col = grid.column({x,z});
                    for (int i = grid.first(col); i < grid.first(col+1); ++i) {
                        if (++work > 8'000'000) return fail("Too many overlapping navigation exclusions");
                        if (area.elevation == WorldPoint::automatic ||
                            std::abs(grid.heights[i] - area.elevation) <= area.tolerance) blocked[i] = 1;
                    }
                }
            }
        }
        // Keep each column sorted for nearest() and keep one sentinel in
        // empty columns. A cut on a bridge must preserve the floor below.
        const auto columns = grid.width() * (grid.end.z - grid.begin.z);
        int write{};
        grid.maxLayers = 1;
        for (int column = 0; column < columns; ++column) {
            const int first = grid.first(column), last = grid.first(column+1);
            const int begin = write;
            for (int i = first; i < last; ++i)
                if (!blocked[i]) grid.heights[write++] = grid.heights[i];
            if (write == begin) grid.heights[write++] = WorldGrid::absent;
            if (!grid.offsets.empty()) grid.offsets[column] = begin;
            grid.maxLayers = std::max(grid.maxLayers,unsigned(write-begin));
        }
        if (grid.maxLayers == 1) grid.offsets.clear();
        else grid.offsets.back() = write;
        grid.heights.resize(write);
        return {};
    }
};
struct WorldSettings {
    float pitch{.5f}, radius{.25f}, height{1.8f}, step{.35f}, slope{45}, margin{1};
    unsigned side{16}, budget{32768};
    std::map<unsigned, WorldRule> rules;
    unsigned ram{64u << 20}, vram{64u << 20}, psRam{128u << 10}, psVram{256u << 10};
    unsigned state{8u << 20}, psState{32u << 10};
    unsigned assetOperations{2}, assetMicros{};
    std::vector<WorldExclusion> exclusions;
    bool operator==(const WorldSettings&) const = default;
    bool valid() const {
        if (exclusions.size() > WorldExclusion::limit || !std::ranges::all_of(exclusions, &WorldExclusion::valid))
            return false;
        if (!assetOperations || assetOperations > 64 || assetMicros > 1000000) return false;
        for (auto n : {ram, vram, psRam, psVram, state, psState})
            if (!n || n > 0x40000000u) return false;
        if (psRam > (2u << 20) || psVram > (1u << 20) || psState > (2u << 20)) return false;
        return pitch >= .01f && pitch <= 10000 && radius >= 0 && radius <= 10000 && height >= .01f && height <= 10000 &&
               step >= 0 && step <= 10000 && slope >= 0 && slope <= 85 && margin >= 0 && margin <= 100000 &&
               side >= 2 && side <= 256 && budget >= 64 && budget <= 0x40000000;
    }
    static WorldSettings canvas() {
        return {.pitch = 8, .radius = 2, .height = 1, .step = 0, .slope = 0, .margin = 16};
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
        const bool layered = std::ranges::adjacent_find(cells, {}, &Cell::key) != cells.end();
        write(layered ? WorldChunk::layeredMagic : WorldChunk::magic);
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
    unsigned side{};
    WorldGrid grid;
    unsigned focusId{}, walkable{}, managed{};
    std::vector<unsigned> interests;
    Vec3 fallback{};
    std::vector<WorldRegionData> regions;
    WorldBudget forecast(unsigned budget, bool disc, unsigned slots = 4) const {
        WorldBudget report{.index = unsigned(regions.size()) * (disc ? 12u : 4u), .budget = budget};
        std::array<unsigned, WorldLimits::maxSlots> values{};
        auto largest = std::span(values).first(std::clamp(slots, 1u, WorldLimits::maxSlots));
        for (const auto& region : regions) {
            auto value = region.upperBytes(disc);
            if (value <= largest.back()) continue;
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
    static Status project(const WorldObject& object, const WorldGrid& grid, WorldSurfaces& surfaces,
                          float slopeY, unsigned& work) {
        using namespace Physics::query;
        for (auto [a,b,c] : object.triangles) {
            if (!WorldBuilder::finite(a) || !WorldBuilder::finite(b) || !WorldBuilder::finite(c))
                return fail("Invalid world triangle coordinates");
            const auto u=sub(b,a), v=sub(c,a);
            const Vec3 normal{u.y*v.z-u.z*v.y,u.z*v.x-u.x*v.z,u.x*v.y-u.y*v.x};
            if (!(normal.y>1.e-10f && normal.y>=length(normal)*slopeY)) continue;
            auto start=grid.at({std::min({a.x,b.x,c.x}),std::min({a.z,b.z,c.z})});
            auto last=grid.at({std::max({a.x,b.x,c.x}),std::max({a.z,b.z,c.z})});
            start.x=std::max(start.x,grid.begin.x);
            start.z=std::max(start.z,grid.begin.z);
            last.x=std::min(last.x,grid.end.x-1);
            last.z=std::min(last.z,grid.end.z-1);
            if (start.x>last.x || start.z>last.z) continue;
            work+=unsigned((last.x-start.x+1)*(last.z-start.z+1));
            if (work>8'000'000) return fail("Too many overlapping triangles. Increase Cell");
            for (int z=start.z;z<=last.z;++z)
                for (int x=start.x;x<=last.x;++x) {
                    auto p=grid.center({x,z});
                    const float dx=p.x-a.x, dz=p.z-a.z;
                    const float s=(dz*v.x-dx*v.z)/normal.y;
                    const float t=(dx*u.z-dz*u.x)/normal.y;
                    if (s < -1.e-5f || t < -1.e-5f || s+t > 1.00001f) continue;
                    const float y=a.y+u.y*s+v.y*t;
                    surfaces.add(grid.column({x,z}),y,y,true);
                }
        }
        return {};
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
        WorldSurfaces surfaces;
        if (!floor)
            for (int col = 0; col < count; ++col) surfaces.add(col, 0, 0, true);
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
                if (ground && !source.flat && !f.object->triangles.empty()) {
                    if (auto status=project(*f.object,grid,surfaces,slopeY,work); !status)
                        return fail(status.error());
                    continue;
                }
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
                        const int column = grid.column({x, z});
                        auto point = grid.center({x, z});
                        const float dx = point.x - p.x, dz = point.z - p.z;
                        if (ground) {
                            const float y = (ext.y - basis.up.x * dx - basis.up.z * dz) / basis.up.y;
                            const auto local = basis.local({dx, y, dz});
                            if (std::abs(local.x) <= ext.x && std::abs(local.z) <= ext.z)
                                surfaces.add(column, source.flat ? 0.f : p.y + y,
                                             source.flat ? 0.f : p.y + y - 2 * ext.y / basis.up.y, true);
                        } else {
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
                            surfaces.add(column, source.flat ? 1.f : p.y + h.y - .0001f,
                                         source.flat ? 0.f : p.y - h.y, false);
                        }
                    }
            }
        if (!surfaces.resolve(grid, int(count), s.height, limit))
            return fail("Map exceeds 262144 navigation surfaces. Increase Cell");
        if (auto status = WorldExclusion::apply(grid, s.exclusions); !status) return fail(status.error());
        return grid;
    }

  public:
    static Result<WorldBake> bake(const WorldSource& source, const WorldSettings& s) {
        if (!s.valid() || source.objects.size() > limit) return fail("Invalid world settings or object count");
        std::vector<Feature> features;
        std::map<unsigned, unsigned> byId;
        WorldBake output;
        output.side = s.side;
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
            if (o.focus) {
                if (!output.focusId) output.focusId = o.id;
                output.interests.push_back(o.id);
            }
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
                (f.rule.residency == Residency::Auto &&
                 (f.object->scripted || (f.role == WalkRole::Floor && f.object->triangles.empty()))))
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
