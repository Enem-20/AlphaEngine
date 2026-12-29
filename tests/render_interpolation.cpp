#include "Check.hpp"
#include <Alpha/Engine/GameFrame.hpp>
#include <Alpha/Engine/FixedMesh.hpp>
#include <Alpha/Engine/RenderInterpolation.hpp>
#include <cmath>
#include <limits>

using namespace Alpha::Engine;

namespace {
struct Member {
    unsigned key;
    Transform current{};
    bool enabled{true};
    Camera3D camera;
    Rectangle rectangle{4, 2};

    unsigned id() const { return key; }
    bool active() const { return enabled; }
    const Transform& transform() const { return current; }
    template<class T> const T* getComponent() const {
        if constexpr (std::is_same_v<T, Transform>) return &current;
        if constexpr (std::is_same_v<T, Camera3D>) return key == 13 ? &camera : nullptr;
        if constexpr (std::is_same_v<T, Rectangle>) return key == 1 ? &rectangle : nullptr;
        return nullptr;
    }
#if !ALPHA_PS1
    ComponentReader components() const { return {}; }
    Result<const Material*> material() const { return nullptr; }
#endif
};

struct Scene {
    template<class T> static constexpr bool hasComponentType = true;
    // All four IDs land in the same bucket. Child slots precede their parents.
    Member items[4]{{1}, {5}, {9}, {13}};
    int parents[4]{-1,2,-1,-1};
    unsigned generation{}, structure{};
    unsigned revision() const { return generation; }
    unsigned hierarchyRevision() const { return structure; }
    unsigned objectCount() const { return 4; }
    int parent(unsigned i) const { return parents[i]; }
    const Member* object(int&, unsigned i) const { return items[i].key ? &items[i] : nullptr; }
    void eachObject(auto visit) const { for (const auto& o : items) visit(o); }
};
bool close(float a, float b) { return std::abs(a-b) < .001f; }
}

int main() {
    int runtime{};
    Scene scene;
    RenderInterpolation history;
    GameFrame frame;
    auto& flat = scene.items[0].current;
    auto& child = scene.items[1].current;
    auto& arm = scene.items[2].current;
    auto& eye = scene.items[3].current;
    child.position = {2,0,0};
    eye.rotation.y = 350;
    CHECK(!history.bytes() && !frame.interpolation());
    MUST(history.capture(runtime,scene));
    const auto reserved = history.bytes();
    CHECK(reserved > 0);
    flat.position = {16,12,0};
    flat.scale.x = 3;
    eye.rotation.y = 10;
    eye.position.z = 12;
    arm.rotation.z = 90;
    arm.scale = {2,2,2};
    arm.position = {4,4,0};
    Levels::follow(child, {}, arm);
    const auto finalChild = child;
    history.prepare(runtime,scene,.5f);
    frame.interpolation(&history);
    const auto& shown = frame.pose(scene.items[1]);
    CHECK(close(shown.position.x, 2+3*std::sqrt(.5f)) && close(shown.position.y, 2+3*std::sqrt(.5f)));
    CHECK(close(shown.rotation.z,45) && close(shown.scale.y,1.5f) && Levels::same(child,finalChild));
    CHECK(close(frame.pose(scene.items[3]).rotation.y,360));
    const detail::FixedCamera camera{scene, &history};
    CHECK(close(camera.view.position.z, 6) && close(camera.view.rotation.y,360));
    MUST(frame.process(scene));
    auto packet = frame.frame();
    CHECK(packet.count == 1);
    CHECK(packet.commands[0].points[0].x == 4 && packet.commands[0].points[0].y == 5);
    CHECK(packet.commands[0].points[2].x == 12 && packet.commands[0].points[2].y == 7);
#if !ALPHA_PS1
    MUST(frame.submitObject(scene.items[3]));
    auto native = frame.frame();
    CHECK(native.objectCount == 1 && native.objects[0].transform == &frame.pose(scene.items[3]));
    CHECK(native.objects[0].transform->position.z == 6 && eye.position.z == 12);
#endif
    frame.begin();
    CHECK(!frame.interpolation() && &frame.pose(scene.items[0]) == &flat);
    // A second presentation between ticks still starts at the same simulation pose.
    history.prepare(runtime,scene,.75f);
    CHECK(history.pose(1,flat).position.x == 12 && flat.position.x == 16);
    history.prepare(runtime,scene,-.5f);
    CHECK(history.pose(1,flat).position.x == 0);
    history.prepare(runtime,scene,std::numeric_limits<float>::quiet_NaN());
    CHECK(&history.pose(1,flat) == &flat);
    history.prepare(runtime,scene,2);
    CHECK(&history.pose(1,flat) == &flat);
    history.reset(9);
    history.prepare(runtime,scene,.2f);
    CHECK(&history.pose(5,child) == &child && &history.pose(9,arm) == &arm);
    CHECK(history.pose(1,flat).position.x != flat.position.x);

    MUST(history.capture(runtime,scene));
    CHECK(history.bytes() == reserved);
    flat.position.x = 20;
    // Two ticks before a display use only the latest pair.
    MUST(history.capture(runtime,scene));
    flat.position.x = 26;
    arm.position.x += 100;
    child.position.x += 100;
    history.teleportDistance(10);
    history.prepare(runtime,scene,.5f);
    CHECK(history.pose(1,flat).position.x == 23);
    CHECK(&history.pose(9,arm) == &arm && &history.pose(5,child) == &child);
    scene.items[0].key = 17;
    history.prepare(runtime,scene,.1f);
    CHECK(&history.pose(17,flat) == &flat && &history.pose(1,flat) == &flat);
    scene.items[2].key = 0;
    scene.items[0].enabled = false;
    MUST(history.capture(runtime,scene));
    scene.items[0].enabled = true;
    scene.items[2].key = 9;
    history.prepare(runtime,scene,.5f);
    CHECK(&history.pose(17,flat) == &flat && &history.pose(5,child) == &child);
    MUST(history.capture(runtime,scene));
    ++scene.generation;
    history.prepare(runtime,scene,.5f);
    CHECK(&history.pose(13,eye) == &eye);
    MUST(history.capture(runtime,scene));
    ++scene.structure;
    history.prepare(runtime,scene,.5f);
    CHECK(&history.pose(13,eye) == &eye);
    eye = {};
    arm = {};
    child = {.position={2,0,0}};
    MUST(history.capture(runtime,scene));
    // Euler angles differ by 180 degrees on every axis, but the camera's
    // physical orientation is unchanged. Its right vector must stay horizontal.
    eye.rotation = {180,180,180};
    arm.rotation.y = 90;
    Levels::follow(child,{},arm);
    history.prepare(runtime,scene,.5f);
    CHECK(close(Levels::Basis(history.pose(13,eye).rotation).right.x,1));
    CHECK(close(history.pose(5,child).position.x,std::sqrt(2.f)));
    CHECK(close(history.pose(5,child).position.z,-std::sqrt(2.f)));
    scene.parents[2] = 1;
    CHECK_ERROR(history.capture(runtime,scene));
    CHECK(&history.pose(9,arm) == &arm);
    history.reset();
    CHECK(!history.bytes());
}
