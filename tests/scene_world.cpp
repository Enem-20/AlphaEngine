#include "Check.hpp"
#include <Alpha/Engine/Authoring/WorldBuilder.hpp>
#include <Alpha/Engine/SceneWorld.hpp>
#include <cstring>

using namespace Alpha::Engine;

namespace {
constexpr WorldRegion regions[]{{"a", {0, 0, 0}, 4, 6}, {"b", {20, 0, 0}, 4, 6}};
constexpr unsigned managed[]{101, 303};
constexpr unsigned offsets[]{0, 1, 2};
constexpr WorldDefinition world{"Map", regions, managed, offsets, {20, 0, 0}, 202, 256, true};
struct Mock {
    std::string files[2];
    Mock() {
        for (unsigned id = 0; id < 2; ++id) {
            Authoring::WorldRegionData entry{};
            entry.objects = {managed[id]};
            entry.cells = {{0, 0}, {1, 0}};
            files[id] = entry.encode(id, {});
        }
    }
};
struct Reader {
    Status index(Mock& mock, auto entries, auto* records) {
        for (unsigned i = 0; i < entries.size(); ++i) records[i].bytes = unsigned(mock.files[i].size());
        return {};
    }
    Status begin(Mock& mock, const char* path, const auto&, unsigned char* dest) {
        auto& file = mock.files[path[0] - 'a'];
        std::memcpy(dest, file.data(), file.size());
        return {};
    }
    Result<bool> poll(const auto&, unsigned char*) { return true; }
    void finish() {}
};
struct Scenes {
    struct Item {
        bool active{true};
        Transform pose{};
        Transform& transform() { return pose; }
        void setActive(bool v) { active = v; }
    } objects[3];
    unsigned order[3]{303, 202, 101};
    struct Level {
        const char* name;
        const unsigned* sourceIds;
        unsigned count;
    };
    const char* name{"Map"};
    unsigned version{};
    unsigned revision() const { return version; }
    int view{1};
    Level currentLevel() { return {name, order, 3}; }
    int camera(Mock&) { return view; }
    Item* object(Mock&, unsigned i) {
        CHECK(i < 3);
        return &objects[i];
    }
};
using Session = SceneWorld<Mock, Scenes, 4, Reader>;

Status tick(Session& s, Mock& mock, Scenes& scenes, const WorldDefinition& def = world) {
    for (int i = 0; i < 8; ++i) {
        auto status = s.update(mock, scenes, {&def, 1});
        if (!status || !s.usage().pending) return status;
    }
    return fail("World did not settle");
}

void bindings() {
    Mock mock;
    for (bool reverse : {false, true}) {
        Scenes scene;
        unsigned a = reverse ? 0 : 2, b = 2 - a;
        if (reverse) std::swap(scene.order[0], scene.order[2]);
        scene.objects[1].pose.position.z = 100; // ignored for 2D focus
        Session session;
        MUST(session.update(mock, scene, {&world, 1}));
        CHECK(session.usage().pending && !scene.objects[a].active && !scene.objects[b].active);
        MUST(tick(session, mock, scene));
        CHECK(scene.objects[a].active && scene.objects[1].active && !scene.objects[b].active);
        unsigned seen = 0;
        session.each([&](unsigned id, const auto& chunk) {
            CHECK(id == 0 && chunk.object(0) == 101 && chunk.triangleCount() == 4);
            ++seen;
        });
        CHECK(seen == 1);
        scene.objects[1].pose.position.x = 20;
        MUST(tick(session, mock, scene));
        CHECK(!scene.objects[a].active && scene.objects[1].active && scene.objects[b].active);
        CHECK(session.usage().evicted == 1 && session.usage().loaded == 2 && session.usage().peak <= world.budget);
    }
}

void camera() {
    Mock mock;
    Scenes scene;
    auto def = world;
    def.flat = false;
    def.focusId = 0;
    Session session;
    MUST(tick(session, mock, scene, def));
    CHECK(scene.objects[2].active && !scene.objects[0].active);
    scene.objects[1].pose.position.z = 20;
    MUST(tick(session, mock, scene, def));
    CHECK(!scene.objects[2].active && !scene.objects[0].active);
    scene.view = -1;
    MUST(tick(session, mock, scene, def));
    CHECK(!scene.objects[2].active && scene.objects[0].active);
    Scenes other;
    other.name = "Other";
    Session ignored;
    MUST(tick(ignored, mock, other));
    CHECK(!ignored.usage().used && other.objects[0].active && other.objects[2].active);
}

void reload() {
    Mock mock;
    Scenes scenes;
    Session session;
    MUST(tick(session, mock, scenes));
    CHECK(scenes.objects[2].active && !scenes.objects[0].active);
    std::swap(scenes.order[0], scenes.order[2]);
    ++scenes.version;
    MUST(tick(session, mock, scenes));
    CHECK(!scenes.objects[2].active && scenes.objects[0].active);
    scenes.name = "Other";
    scenes.objects[2].active = true;
    ++scenes.version;
    MUST(tick(session, mock, scenes));
    CHECK(!session.usage().used && scenes.objects[0].active && scenes.objects[2].active);
    scenes.name = "Map";
    ++scenes.version;
    MUST(session.update(mock, scenes, {&world, 1}));
    CHECK(session.usage().pending);
    scenes.name = "Other";
    ++scenes.version;
    MUST(tick(session, mock, scenes));
    CHECK(!session.usage().pending && !session.usage().used);
}

void invalid() {
    Mock mock;
    Scenes scenes;
    auto reject = [&](const WorldDefinition& def) {
        Session session;
        CHECK_ERROR(tick(session, mock, scenes, def));
        CHECK(!session.usage().used && scenes.objects[0].active && scenes.objects[2].active);
    };
    auto def = world;
    scenes.order[1] = 101;
    reject(def);
    scenes.order[1] = 202;
    def.focusId = 101;
    reject(def);
    def.focusId = 404;
    reject(def);
    def = world;
    constexpr unsigned duplicate[]{101, 101}, missing[]{101, 404}, unordered[]{0, 3, 2};
    def.managed = duplicate;
    reject(def);
    def.managed = missing;
    reject(def);
    def = world;
    def.offsets = unordered;
    reject(def);
    def.offsets = {};
    reject(def);
    const WorldDefinition repeated[]{world, world};
    Session other;
    CHECK_ERROR(other.update(mock, scenes, repeated));
    for (auto offset : {0u, 32u, 36u}) {
        Session session;
        mock.files[0][offset] ^= 1;
        CHECK_ERROR(tick(session, mock, scenes));
        CHECK(!session.usage().resident && !session.usage().pending && !scenes.objects[2].active);
        mock.files[0][offset] ^= 1;
        MUST(tick(session, mock, scenes));
        CHECK(session.usage().resident == 1 && scenes.objects[2].active);
    }
}
} // namespace
int main() {
    bindings();
    camera();
    reload();
    invalid();
}
