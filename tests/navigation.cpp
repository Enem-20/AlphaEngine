#include "Check.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Engine/CharacterMotorSystem.hpp>
#include <Alpha/Engine/NpcSystem.hpp>
#include <Alpha/Engine/WorldChunk.hpp>

using namespace Alpha::Engine;
using namespace Alpha::Engine::Physics;
using namespace Alpha::Engine::AI;

namespace {
void streaming() {
    auto cell = [](unsigned x) {
        std::array<unsigned char, WorldChunk::headerBytes + 8> bytes{};
        unsigned offset{};
        for (auto value : {WorldChunk::magic, x, 0u, 1u, std::bit_cast<unsigned>(1.f), 0u, 0u, 1u, x, 0u, 0u})
            for (unsigned i = 0; i < 32; i += 8) bytes[offset++] = static_cast<unsigned char>(value >> i);
        return bytes;
    };
    auto a = cell(0), b = cell(1), c = cell(2), d = cell(3);
    const auto left = MUST(WorldChunk::open(a)), mid = MUST(WorldChunk::open(b));
    const auto right = MUST(WorldChunk::open(c)), next = MUST(WorldChunk::open(d));
    WorldChunk parts[]{left, mid, right};
    WorldChunk::Resident cache[3]{};
    NavTriangle triangles[6];
    unsigned generated{};
    CHECK(WorldChunk::refresh(parts, triangles, cache, generated) && generated == 6);
    CHECK(triangles[2].adjacent[2] == 1 && triangles[3].adjacent[0] == 4);
    parts[0] = next;
    CHECK(!WorldChunk::refresh(parts, triangles, std::span(cache).first(2), generated));
    CHECK(WorldChunk::refresh(parts, triangles, cache, generated) && generated == 2);
    CHECK(triangles[0].adjacent[2] == NavTriangle::none && triangles[0].vertices[0].x == 1);
    CHECK(triangles[1].adjacent[0] == 2 && triangles[2].adjacent[2] == 1 && triangles[3].adjacent[0] == 4);
    NavVisit scratch[6];
    Vec3 path[12];
    CHECK(NavMesh(triangles).findPath({1.1f,0,.1f}, {3.9f,0,.9f}, scratch, path));
    WorldChunk hole[]{next, mid};
    CHECK(WorldChunk::refresh(hole, triangles, cache, generated) && !generated);
    CHECK(triangles[1].adjacent[0] == NavTriangle::none && triangles[2].adjacent[2] == NavTriangle::none);
    CHECK(!NavMesh(std::span(triangles).first(4)).findPath({1.1f,0,.1f}, {3.9f,0,.9f}, scratch, path));
    cache[1] = {};
    CHECK(WorldChunk::refresh(hole, triangles, cache, generated) && generated == 2);
}

void tiles(std::span<NavTriangle> cells, unsigned width) {
    for (unsigned i = 0; i < cells.size() / 2; ++i) {
        const float x = float(i % width), z = float(i / width);
        Vec3 a{x, 0, z}, b{x + 1, 0, z}, c{x, 0, z + 1}, d{x + 1, 0, z + 1};
        cells[i * 2] = {{a, b, c}};
        cells[i * 2 + 1] = {{b, d, c}};
    }
    CHECK(connectNavMesh(cells));
}

void localChanges() {
    NavTriangle cells[80];
    tiles(cells, 20);
    NavBlock storage[3];
    NavOverlay overlay;
    CHECK(!overlay.bind(cells, std::span(storage).first(2)));
    CHECK(overlay.bind(cells, storage));
    NavMesh mesh(overlay);
    NavVisit scratch[80];
    Vec3 path[160];
    auto route = [&] { return mesh.findPath({.2f, 0, .2f}, {4.8f, 0, .8f}, scratch, path); };
    const auto straight = route();
    CHECK(straight);
    SpatialBounds cut[]{{{2, -1, 0}, {3, 1, 1}}, {{2, -1, 0}, {3, 1, 1}}};
    auto revision = overlay.revision();
    CHECK(overlay.rebuild(cut[0], cut) < 20 && overlay.revision() != revision);
    CHECK(!mesh.walkable(4) && !mesh.walkable(5) && mesh.walkable(3) && mesh.walkable(6));
    CHECK(!storage[2].blocked);
    CHECK(route().size > straight.size);
    revision = overlay.revision();
    overlay.rebuild(cut[0], std::span(cut).first(1));
    CHECK(overlay.revision() == revision && !mesh.walkable(4));
    cut[1] = {{2, -1, 1}, {3, 1, 2}};
    overlay.rebuild(cut[1], cut);
    CHECK(!route());
    overlay.rebuild(cut[0], std::span(cut).last(1));
    CHECK(route().size == straight.size);
    overlay.rebuild(cut[1], {});
    CHECK(mesh.walkable(44) && mesh.walkable(45));
    // Only one half of the square intersects this small box.
    cut[0] = {{2.1f, -.1f, .1f}, {2.2f, .4f, .2f}};
    overlay.rebuild(cut[0], cut);
    CHECK(!mesh.walkable(4) && mesh.walkable(5));
}

void links() {
    NavTriangle cells[]{{{{0,0,0},{2,0,0},{0,0,2}}}, {{{3,0,0},{5,0,0},{3,0,2}}},
                        {{{3,4,0},{5,4,0},{3,4,2}}}};
    NavOverlay overlay;
    NavConnection connections[2];
    CHECK(overlay.bind(cells, {}, connections));
    NavMesh mesh(overlay);
    Vec3 start{.25f,0,.25f}, end{3.25f,4,.25f};
    NavLink door{.from = {.5f,0,.5f}, .to = {3.5f,0,.5f}, .enabled = false};
    NavLink ladder{.from = door.to, .to = {3.5f,4,.5f}, .kind = NavLink::Ladder, .bidirectional = false};
    CHECK(overlay.setLink(0, door) && overlay.setLink(1, ladder));
    NavVisit scratch[3];
    Vec3 path[8];
    CHECK(!mesh.findPath(start, end, scratch, path));
    door.enabled = true;
    CHECK(overlay.setLink(0, door));
    CHECK(!mesh.findPath(end, start, scratch, path));
    auto tiny = mesh.findPath(start, end, scratch, std::span(path).first(5));
    CHECK(tiny.status == NavPath::Status::NeedWaypoints && tiny.size == 7);
    auto found = mesh.findPath(start, end, scratch, path);
    CHECK(found && found.link == 0 && found.entry == 1 && !found.reverse);
    CHECK(path[found.entry].x == door.from.x && path[found.entry + 1].x == door.to.x);
    auto back = mesh.findPath(door.to, start, scratch, path);
    CHECK(back && back.link == 0 && back.reverse);
    const SpatialBounds wall{{2, -1, 0}, {2.5f, 1, 1}};
    overlay.rebuild(wall, {&wall, 1});
    CHECK(!mesh.findPath(start, end, scratch, path));
    overlay.rebuild(wall, {});
    CHECK(mesh.findPath(start, end, scratch, path));
    door.kind = NavLink::Jump;
    door.arc = 2;
    CHECK(overlay.setLink(0, door));
    CHECK(!mesh.findPath(start, end, scratch, path, [](Vec3, Vec3 b) { return b.y < 1.5f || b.x >= 3; }));
    door.duration = 0;
    CHECK(!overlay.setLink(0, door) && !overlay.setLink(2, ladder));
    CHECK(mesh.findPath(start, end, scratch, path));

    NavTriangle floor[2];
    tiles(floor, 1);
    CHECK(overlay.bind(floor, {}, connections));
    NavMesh corridor(overlay);
    NavLink gate{.from = {.2f,0,.2f}, .to = {.8f,0,.8f}, .enabled = false, .bidirectional = false};
    CHECK(overlay.setLink(0, gate));
    CHECK(!corridor.findPath(gate.from, gate.to, scratch, path));
    gate.enabled = true;
    CHECK(overlay.setLink(0, gate));
    CHECK(corridor.findPath(gate.from, gate.to, scratch, path).link == 0);
    CHECK(!corridor.findPath(gate.to, gate.from, scratch, path));
    CHECK(overlay.removeLink(0) && corridor.findPath(gate.to, gate.from, scratch, path));
}

void movingObstacle(char* executable) {
    auto game = MUST(Runtime::create({.workers = 1, .headless = true}, executable));
    auto* actor = MUST(game.createObject("Patrol"));
    auto* npc = MUST(actor->addComponent<Npc>());
    auto* patrol = MUST(actor->addComponent<Patrol>());
    actor->transform().position = {.25f, 0, .25f};
    patrol->count = 1;
    patrol->points[0] = {3.75f, 0, .75f};
    auto* door = MUST(game.createObject("Door"));
    auto* obstacle = MUST(door->addComponent<NavObstacle>());
    door->transform() = {{2.5f, 1, .5f}, {}, {.9f, 2, .9f}};
    NavTriangle cells[40];
    tiles(cells, 20);
    NavMesh mesh(cells);
    NpcSystem<2,2,40,2> system;
    auto step = [&] { MUST(system.step(game, mesh, .1f)); };
    step();
    CHECK(npc->mode == Npc::Mode::Blocked && system.rebuiltTriangles() == 2);
    step();
    CHECK(!system.rebuiltTriangles());
    door->transform().position.x = 15.5f;
    step();
    CHECK(system.rebuiltTriangles() == 4 && npc->velocity.x > 0);
    door->transform().position.x = 16.5f;
    step();
    CHECK(system.rebuiltTriangles() == 4 && !system.plans());
    door->transform().position.x = 2.5f;
    step();
    CHECK(npc->mode == Npc::Mode::Blocked);
    obstacle->enabled = false;
    step();
    CHECK(system.rebuiltTriangles() == 2 && npc->velocity.x > 0);
    obstacle->enabled = true;
    obstacle->height = -1;
    CHECK_ERROR(system.step(game, mesh, .1f));
}

void crossing(char* executable, unsigned kind) {
    auto game = MUST(Runtime::create({.workers = 1, .headless = true}, executable));
    auto* actor = MUST(game.createObject("Patrol"));
    auto* npc = MUST(actor->addComponent<Npc>());
    auto* patrol = MUST(actor->addComponent<Patrol>());
    auto* motor = MUST(actor->addComponent<CharacterMotor>());
    auto* control = MUST(game.createObject("Switch"));
    auto* link = MUST(control->addComponent<NavLink>());
    const bool vertical = kind == NavLink::Lift || kind == NavLink::Ladder;
    const float x = vertical ? 0 : 3, y = vertical ? 4 : 0;
    NavTriangle cells[]{{{{0,0,0},{2,0,0},{0,0,2}}}, {{{x,y,0},{x+2,y,0},{x,y,2}}}};
    NavMesh mesh(cells);
    NpcSystem<2,2,8,2> system;
    CharacterMotorSystem<2,2> motors;
    link->kind = kind;
    link->wait = kind == NavLink::Lift ? .5f : 0;
    link->from = actor->transform().position = {.25f,0,.25f};
    link->to = patrol->points[0] = {x+.25f, y, .25f};
    patrol->count = 1;
    link->enabled = false;
    MUST(system.step(game, mesh, .25f));
    CHECK(npc->mode == Npc::Mode::Blocked);
    link->enabled = true;
    auto step = [&] {
        MUST(system.step(game, mesh, .25f));
        MUST(motors.step(game, .25f, Queries3D({})));
        CHECK(npc->traversing && npc->velocity.y == motor->velocity.y);
    };
    if (kind == NavLink::Lift) {
        step();
        link->enabled = false;
        MUST(system.step(game, mesh, .25f));
        CHECK(!npc->traversing && npc->mode == Npc::Mode::Blocked);
        link->enabled = true;
        step();
        step();
        CHECK(npc->mode == Npc::Mode::Waiting && actor->transform().position.y == 0);
    }
    step();
    step();
    auto p = actor->transform().position;
    CHECK(npc->mode == Npc::Mode::Traversing);
    CHECK(p.y == (kind == NavLink::Jump ? link->arc : y * .5f) && p.x == .25f + x * .5f);
    if (kind == NavLink::Jump) {
        const auto actorId = actor->id(), switchId = control->id();
        auto save = MUST(game.serializeGame());
        npc->crossing.enabled = false;
        MUST(game.deserializeGame(save));
        actor = game.findObject(actorId);
        control = game.findObject(switchId);
        CHECK(actor && control);
        npc = actor->getComponent<Npc>();
        motor = actor->getComponent<CharacterMotor>();
        link = control->getComponent<NavLink>();
        CHECK(npc && motor && link && npc->crossing.enabled && npc->elapsed == .5f);
    }
    // A committed traversal survives stream-out and clearing planner state.
    MUST(game.createObject("Revision"));
    system.invalidate();
    NavMesh empty(std::span<const NavTriangle>{});
    MUST(system.step(game, empty, .25f));
    step();
    CHECK(actor->transform().position.x == link->to.x && actor->transform().position.y == y);
    CHECK(!npc->crossing.enabled);
    MUST(system.step(game, mesh, .25f));
    CHECK(!npc->traversing);
}
}

int main(int, char** argv) {
    static_assert(sizeof(NpcSystem<>) < 200);
    streaming();
    localChanges();
    links();
    movingObstacle(argv[0]);
    for (auto kind : {NavLink::Door, NavLink::Ladder, NavLink::Jump, NavLink::Lift}) crossing(argv[0], kind);
}
