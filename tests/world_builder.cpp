#include "Check.hpp"
#include <Alpha/Engine/Authoring/WorldBuilder.hpp>

using namespace Alpha::Engine;
using namespace Alpha::Engine::Authoring;
namespace {
auto bytes(const std::string& s) {
    return std::span(reinterpret_cast<const unsigned char*>(s.data()), s.size());
}
WorldObject item(unsigned id, Vec3 p, Vec3 size, WalkRole role) {
    return {.id = id, .pose = {.position = p, .scale = size}, .role = role};
}
void route() {
    WorldSettings config{.pitch = 1, .radius = .2f, .side = 4};
    WorldSource shape{.name = "Room"};
    shape.objects.push_back(item(100, {0, -.5f, 0}, {16, 1, 8}, WalkRole::Floor));
    shape.objects.push_back(item(37, {0, 1, 0}, {1, 2, 2}, WalkRole::Wall));
    auto& actor = shape.objects.emplace_back(item(888, {1, 1, 0}, {1, 1, 1}, WalkRole::Ignore));
    actor.focus = true;
    auto built = MUST(WorldBuilder::bake(shape, config));
    CHECK(built.regions.size() == 8 && built.managed == 1 && built.focusId == 888);
    CHECK(!built.grid.walkable({0, 0}) && built.grid.walkable({2, 2}));
    auto route = MUST(WorldRouter::find(built.grid, {{{-6, 0}, {6, 0}}}));
    CHECK(route.size() > 13 && route.front().x == -6 && route.back().x == 6);
    for (auto t : route)
        CHECK(built.grid.walkable(t));
    auto corners = WorldRouter::corners(built.grid, route, false);
    CHECK(corners.size() >= 4 && corners.size() < route.size());
    shape.objects[1].pose.scale.z = 8;
    auto blocked = MUST(WorldBuilder::bake(shape, config));
    CHECK_ERROR(WorldRouter::find(blocked.grid, {{{-6, 0}, {6, 0}}}));
    config.rules[37].role = WalkRole::Ignore;
    auto open = MUST(WorldBuilder::bake(shape, config));
    CHECK(MUST(WorldRouter::find(open.grid, {{{-6, 0}, {6, 0}}})).size() == 13);
    auto sized = open.forecast(32768, true);
    CHECK(sized.fitsPeak() && sized.index == 96 && sized.largest == 4096);
    CHECK(!open.forecast(4096, true).fitsOne());
    CHECK(!open.forecast(8192, true).fitsPeak());
    CHECK(open.forecast(8192, true, 1).peak == 96 + 4096);
    CHECK(open.forecast(65536, true, 9).peak == 96 + 8 * 4096);
    CHECK(open.forecast(8192, false).fitsPeak());
}
void packed() {
    WorldSettings settings{.pitch = 1, .radius = 0, .side = 4};
    WorldSource source{.name = "Canvas", .flat = true, .width = 8, .height = 4};
    source.objects.push_back(item(154, {2, 0, 2}, {1, 1, 1}, WalkRole::Ignore));
    source.objects.push_back(item(11, {7, 0, 3}, {1, 1, 1}, WalkRole::Ignore));
    source.objects[1].parent = 154;
    auto result = MUST(WorldBuilder::bake(source, settings));
    CHECK(result.managed == 2 && result.regions[0].objects.size() == 2);
    CHECK(result.regions[0].load > 5 && result.regions[0].center.y == 2 && result.regions[0].center.z == 0);
    auto raw = result.regions[0].encode(0, settings);
    CHECK(raw.size() == result.regions[0].bytes());
    auto unaligned = std::string(1, '!') + raw;
    auto view = MUST(WorldChunk::open(bytes(unaligned).subspan(1)));
    CHECK(view.objectCount() == 2 && view.object(0) == 11 && view.object(1) == 154 && !view.object(2));
    CHECK(view.triangleCount() == 32 && view.region() == 0);
    Physics::NavTriangle triangles[32];
    CHECK(!view.unpack(std::span(triangles).first(31)) && view.unpack(triangles));
    Physics::NavMesh navigation(triangles);
    Physics::NavVisit visits[32];
    Vec3 path[66];
    CHECK(navigation.findPath({.5f, 0, .5f}, {3.5f, 0, 3.5f}, visits, path));
    for (auto& t : triangles)
        for (auto n : t.adjacent)
            if (n != Physics::NavTriangle::none) {
                const auto reverse = std::ranges::find(triangles[n].adjacent, unsigned(&t - triangles));
                CHECK(reverse != std::end(triangles[n].adjacent));
            }
    CHECK_ERROR(WorldChunk::open(bytes(raw).subspan(1)));
    CHECK_ERROR(WorldChunk::open(bytes(raw).first(raw.size() - 1)));
    raw[WorldChunk::headerBytes] = 0;
    CHECK_ERROR(WorldChunk::open(bytes(raw)));
    source.objects[0].parent = 11;
    CHECK_ERROR(WorldBuilder::bake(source, settings));
    source.objects[0].parent = 0;
    source.objects[1].scripted = true;
    CHECK(!MUST(WorldBuilder::bake(source, settings)).managed);
    settings.rules[154].residency = Residency::Stream;
    CHECK(!MUST(WorldBuilder::bake(source, settings)).managed);
    settings.rules[11].residency = Residency::Stream;
    CHECK(MUST(WorldBuilder::bake(source, settings)).managed == 2);
    source.objects[1].persistent = true;
    CHECK(!MUST(WorldBuilder::bake(source, settings)).managed);
    settings.pitch = .0001f;
    CHECK_ERROR(WorldBuilder::bake(source, settings));
}
void elevation() {
    WorldSettings config{.pitch = 1, .radius = 0, .side = 4};
    WorldSource shape{.name = "Steps"};
    shape.objects.push_back(item(100, {-2, -.5f, 0}, {4, 1, 4}, WalkRole::Floor));
    shape.objects.push_back(item(101, {2, .5f, 0}, {4, 1, 4}, WalkRole::Floor));
    auto blocked = MUST(WorldBuilder::bake(shape, config));
    CHECK_ERROR(WorldRouter::find(blocked.grid, {{{-2, 0}, {2, 0}}}));
    config.step = 1;
    auto built = MUST(WorldBuilder::bake(shape, config));
    auto path = MUST(WorldRouter::find(built.grid, {{{-2, 0}, {2, 0}}, true}));
    CHECK(path.front() == path.back() && path.size() == 9);
    CHECK(built.grid.position({-2, 0}, false).y == 0 && built.grid.position({2, 0}, false).y == 1);
    CHECK(built.regions.front().tile.x == -1 && built.regions.front().tile.z == -1);
}
void exclusions() {
    WorldSettings config{.pitch = 1, .radius = 0, .side = 4};
    WorldSource world{.name = "Exclusions"};
    world.objects = {item(1, {4, -.5f, 2}, {8, 1, 4}, WalkRole::Floor),
                     item(2, {4, 2.75f, 2}, {8, .5f, 4}, WalkRole::Floor)};
    auto original = MUST(WorldBuilder::bake(world, config));
    CHECK(original.walkable == 64 && original.grid.maxLayers == 2);
    config.exclusions.push_back({3,0,4,4,3,.01f});
    auto bridge = MUST(WorldBuilder::bake(world, config));
    CHECK(bridge.walkable == 60 && bridge.grid.maxLayers == 2);
    CHECK(bridge.grid.layers({3,0}) == 1 && bridge.grid.layers({4,0}) == 2);
    CHECK(bridge.grid.position({3,0},false).y == 0);
    CHECK_ERROR(WorldRouter::find(bridge.grid, {{{.5f,.5f,3}, {7.5f,.5f,3}}}));
    CHECK(MUST(WorldRouter::find(bridge.grid, {{{.5f,.5f,0}, {7.5f,.5f,0}}})).size() == 8);
    auto packed = bridge.regions.front().encode(0,config);
    CHECK(MUST(WorldChunk::open(bytes(packed))).triangleCount() == 56);
    config.exclusions[0] = {3,0,4,4};
    auto both = MUST(WorldBuilder::bake(world, config));
    CHECK(both.walkable == 56 && !both.grid.walkable({3,0}));
    config.exclusions.push_back({0,0,8,4,3,.01f});
    auto single = MUST(WorldBuilder::bake(world,config));
    CHECK(single.walkable == 28 && single.grid.offsets.empty() && single.grid.maxLayers == 1);
    config.exclusions.front().x1 = 0;
    CHECK_ERROR(WorldBuilder::bake(world,config));
    config.exclusions.assign(WorldExclusion::limit + 1, {1,0,2,1});
    CHECK_ERROR(WorldBuilder::bake(world,config));
}
void bridge() {
    WorldSettings config{.pitch = 1, .radius = 0, .side = 4};
    WorldSource world{.name = "Bridge"};
    world.objects = {item(1, {4, -.5f, 2}, {8, 1, 4}, WalkRole::Floor),
                     item(2, {4, 2.75f, 2}, {8, .5f, 2}, WalkRole::Floor)};
    auto bake = MUST(WorldBuilder::bake(world, config));
    const auto& g = bake.grid;
    CHECK(bake.walkable == 48 && g.maxLayers == 2);
    const WorldRoute low{{{.5f, 1.5f, 0}, {7.5f, 1.5f, 0}}}, high{{{.5f, 1.5f, 3}, {7.5f, 1.5f, 3}}};
    auto under = MUST(WorldRouter::find(g, low));
    auto over = MUST(WorldRouter::find(g, high));
    CHECK(under.size() == 8 && under.front().level == 1 && over.front().level == 0);
    CHECK_ERROR(WorldRouter::find(g, {{low.points[0], high.points[1]}}));
    CHECK_ERROR(WorldRouter::find(g, {{{.5f, 1.5f, 1.5f}}}));
    CHECK(g.at({1, 1}) == over[1]);
    for (int i = 0; i < int(g.heights.size()); ++i)
        CHECK(g.index(g.tile(i)) == i);
    auto left = bake.regions[0].encode(0, config);
    auto right = bake.regions[1].encode(1, config);
    WorldChunk chunks[]{MUST(WorldChunk::open(bytes(right))), MUST(WorldChunk::open(bytes(left)))};
    Physics::NavTriangle triangles[96];
    CHECK(!WorldChunk::stitch(chunks, std::span(triangles).first(95)));
    CHECK(WorldChunk::stitch(chunks, triangles));
    for (unsigned i = 0; i < 96; ++i)
        for (unsigned neighbor : triangles[i].adjacent)
            if (neighbor != Physics::NavTriangle::none) {
                CHECK(neighbor < 96 && triangles[i].vertices[0].y == triangles[neighbor].vertices[0].y);
                CHECK(std::ranges::find(triangles[neighbor].adjacent, i) != std::end(triangles[neighbor].adjacent));
            }
    Physics::NavMesh mesh(triangles);
    Physics::NavVisit scratch[96];
    Vec3 points[192];
    Vec3 a{.5f, 0, 1.5f}, b{7.5f, 0, 1.5f};
    auto straight = mesh.findPath(a, b, scratch, points);
    CHECK(straight);
    auto open = [](Vec3 a, Vec3 b) { return a.z < 1 || a.z > 2 || (a.x < 4) == (b.x < 4); };
    auto detour = mesh.findPath(a, b, scratch, points, open);
    CHECK(detour && detour.size > straight.size);
    CHECK(MUST(WorldRouter::find(g, low, open)).size() > under.size());
    a.y = 3;
    CHECK(!mesh.findPath(a, b, scratch, points));
    b.y = 3;
    CHECK(mesh.findPath(a, b, scratch, points));
    chunks[1] = chunks[0];
    CHECK(!WorldChunk::stitch(chunks, triangles));
    left[3] = '1';
    CHECK_ERROR(WorldChunk::open(bytes(left)));
    left[3] = '2';
    left.replace(WorldChunk::headerBytes + 5 * 8, 8, left, WorldChunk::headerBytes + 4 * 8, 8);
    CHECK_ERROR(WorldChunk::open(bytes(left)));
    world.objects.push_back(item(3, {3.5f, 4, 2}, {1, 2, 2}, WalkRole::Wall));
    auto sealed = MUST(WorldBuilder::bake(world, config));
    CHECK_ERROR(WorldRouter::find(sealed.grid, high));
    CHECK(MUST(WorldRouter::find(sealed.grid, low)).size() == 8);
    config.height = 2.6f;
    auto tall = MUST(WorldBuilder::bake(world, config));
    CHECK(tall.grid.maxLayers == 1 && tall.grid.offsets.empty());
    CHECK_ERROR(WorldRouter::find(tall.grid, low));
}
void staircase() {
    WorldSettings config{.pitch = 1, .radius = 0, .step = .25f, .side = 2};
    WorldSource world{};
    for (unsigned i = 0; i < 4; ++i)
        world.objects.push_back(item(i + 1, {i + .5f, .25f * i - .125f, .5f}, {1, .25f, 1}, WalkRole::Floor));
    auto bake = MUST(WorldBuilder::bake(world, config));
    const WorldRoute climb{{{.5f, .5f, 0}, {3.5f, .5f, .75f}}};
    CHECK(MUST(WorldRouter::find(bake.grid, climb)).size() == 4);
    auto first = bake.regions[0].encode(0, config), second = bake.regions[1].encode(1, config);
    CHECK(first[3] == '1' && first.size() == WorldChunk::headerBytes + 16);
    WorldChunk parts[]{MUST(WorldChunk::open(bytes(first))), MUST(WorldChunk::open(bytes(second)))};
    Physics::NavTriangle triangles[8];
    CHECK(WorldChunk::stitch(parts, triangles));
    Physics::NavVisit scratch[8];
    Vec3 path[16];
    CHECK(Physics::NavMesh(triangles).findPath({.5f, 0, .5f}, {3.5f, .75f, .5f}, scratch, path));
    config.step = .24f;
    auto steep = MUST(WorldBuilder::bake(world, config));
    CHECK_ERROR(WorldRouter::find(steep.grid, climb));
}
} // namespace
int main() {
    route();
    packed();
    elevation();
    bridge();
    exclusions();
    staircase();
    return 0;
}
