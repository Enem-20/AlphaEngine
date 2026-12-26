#include <utility>
#include "Check.hpp"
#include <Alpha/Engine/FixedScene.hpp>
#include <Alpha/Contracts/Rectangle.hpp>

using namespace Alpha::Engine;

namespace {
struct Position { int x{}, y{8}; };
struct Velocity { int dx, dy; };
using Scene = FixedScene<3, Velocity, Position, Rectangle>;
}

int main() {
    {
        BasicScene<detail::ScenePolicy<64, true, 1024>, Position> sparse;
        for (unsigned i = 1; i <= 193; ++i) CHECK(sparse.createObject());
        for (unsigned i = 2; i < 192; ++i) CHECK(sparse.destroyObject(*sparse.findObject(i)));
        unsigned seen = 0;
        sparse.eachObject([&](auto& o) {
            ++seen;
            if (o.id() == 1) CHECK(sparse.destroyObject(*sparse.findObject(192)));
        });
        CHECK(seen == 2);
        auto* next = sparse.createObject();
        CHECK(next && next->id() == 1216 && !sparse.findObject(192));
        seen = 0;
        std::as_const(sparse).eachObject([&](auto&) { ++seen; });
        CHECK(seen == 3);
    }
    Scene scene, other;
    CHECK(scene.size() == 0);
    auto* first = scene.createObject();
    auto* second = scene.createObject();
    auto* third = scene.createObject();
    CHECK(first && second && third && scene.size() == 3);
    CHECK(!scene.createObject());
    CHECK(!first->getComponent<Position>());
    CHECK(!first->removeComponent<Position>());
    auto* position = first->addComponent<Position>();
    CHECK(position && position->y == 8);
    CHECK(!first->addComponent(Position{77, 66}));
    CHECK(first->getComponent<Position>() == position && position->x == 0);
    CHECK(first->addComponent(Velocity{3, -2}));
    CHECK(first->addComponent(Rectangle{8, 12}));
    CHECK(second->addComponent(Position{20, 30}));
    CHECK(third->addComponent(Velocity{6, 2}));

    int visits = 0;
    scene.each<Position, Velocity>([&](Position& p, const Velocity& v) {
        p.x += v.dx;
        p.y += v.dy;
        ++visits;
    });
    CHECK(visits == 1 && position->x == 3 && position->y == 6);
    CHECK(second->getComponent<Position>()->x == 20);
    const Scene& view = scene;
    const Scene::Object& player = *first;
    static_assert(std::is_same_v<decltype(player.getComponent<Position>()), const Position*>);
    CHECK(player.getComponent<Position>() == position);
    view.each<Rectangle, Position>([&](auto& rect, auto& p) {
        static_assert(std::is_same_v<decltype(p), const Position&>);
        CHECK(rect.width == 8 && &p == position);
        ++visits;
    });
    CHECK(visits == 2);
    CHECK(first->removeComponent<Velocity>());
    CHECK(!other.destroyObject(*first));
    CHECK(scene.destroyObject(*second) && !scene.destroyObject(*second));
    CHECK(!second->getComponent<Position>() && !second->addComponent<Velocity>());
    CHECK(scene.destroyObject(*third) && scene.size() == 1);
    scene.each<Velocity>([&](Velocity&) { ++visits; });
    CHECK(visits == 2);

    for (int i = 0; i < 64; ++i) {
        auto* left = scene.createObject();
        auto* right = scene.createObject();
        CHECK(left && right && left != right && !scene.createObject());
        CHECK(!left->getComponent<Velocity>() && !right->getComponent<Position>());
        CHECK(left->addComponent(Velocity{i, i}));
        auto* reset = right->addComponent<Position>();
        CHECK(reset && reset->x == 0 && reset->y == 8);
        CHECK(scene.destroyObject(*left) && scene.destroyObject(*right));
    }
    CHECK(first->getComponent<Position>() == position && position->x == 3);
    CHECK(scene.destroyObject(*first) && scene.size() == 0);
    scene.each<Position>([&](Position&) { ++visits; });
    CHECK(visits == 2);
}
