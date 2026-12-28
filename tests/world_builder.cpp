#include "Check.hpp"
#include <Alpha/Engine/Authoring/WorldBuilder.hpp>

using namespace Alpha::Engine;
using namespace Alpha::Engine::Authoring;
namespace {
auto bytes(const std::string& s) { return std::span(reinterpret_cast<const unsigned char*>(s.data()), s.size()); }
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
    for (auto t : route) CHECK(built.grid.walkable(t));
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
} // namespace
int main() {
    route();
    packed();
    elevation();
    return 0;
}
