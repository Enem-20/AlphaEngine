#include "Check.hpp"
#include "../src/tools/server/ProjectScene.hpp"
#include <Alpha/Engine/Authoring/SceneBuild.hpp>
#include <chrono>
#include <thread>

using namespace Alpha::Engine;
using Project = Authoring::SceneProject<Authoring::LevelFormat>;
using SceneObject = Project::Scene::Object;
using Editor::NetworkAuthoring;
using Editor::preparePlayerSlots;
using Editor::prepareProjectScene;

static SceneObject item(int id, int parent = 0) {
    SceneObject object;
    object.id = id;
    object.parent = parent;
    object.name = "Actor";
    object.parts.spatial = false;
    object.width = object.height = 8;
    object.color = "#ffffff";
    return object;
}

static std::span<const unsigned> members(const char* name) {
    static constexpr unsigned managed[]{1, 4};
    return std::string_view(name) == "Play" ? std::span<const unsigned>(managed) : std::span<const unsigned>{};
}

static void players() {
    Project defaults{{{"Default", {item(1)}}}};
    defaults.scenes[0].objects.front().components.push_back({"PlayerInput", {}});
    MUST(preparePlayerSlots(defaults, 2));
    MUST(prepareProjectScene(defaults));
    const auto& duo = defaults.scenes[0].objects;
    CHECK(duo.size() == 2 && duo[1].bits("PlayerInput", "player", 0) == 1);
    CHECK(duo[0].bits("NetworkPrediction", "player", 0) == 1 && duo[1].bits("NetworkPrediction", "player", 0) == 2);
    Project project{{{"Play", {item(3, 2), item(1), item(2, 5), item(5)}}}};
    project.scenes[0].objects[2].components.push_back({"PlayerInput", {{"player", 0}}});
    project.scenes[0].objects[2].components.push_back({"Target", {{"child", 3}, {"other", 5}, {"number", 3}}});
    Editor::ComponentSource refs;
    refs.value.type = "Target";
    refs.objectReferences = {"child", "other"};
    CHECK_ERROR(preparePlayerSlots(project, 0));
    CHECK_ERROR(preparePlayerSlots(project, 9));
    auto peer = project;
    MUST(preparePlayerSlots(project, 8, members, {&refs, 1}));
    MUST(preparePlayerSlots(project, 8, members));
    MUST(preparePlayerSlots(peer, 8, members));
    auto& scene = project.scenes[0];
    CHECK(Editor::automaticProjectScene(scene));
    const auto& objects = scene.objects;
    CHECK(objects.size() == 18);
    for (unsigned i = 4; i < objects.size(); i += 2) {
        CHECK(objects[i].parent == 5 && objects[i+1].parent == objects[i].id);
        CHECK(objects[i].id == peer.scenes[0].objects[i].id && objects[i].id != 4);
        CHECK(objects[i+1].id == peer.scenes[0].objects[i+1].id && objects[i+1].id != 4);
        CHECK(objects[i].x > 0 && objects[i].x == objects[i+1].x);
        CHECK(objects[i].bits("PlayerInput", "player", 0) == (i-2)/2);
        CHECK(objects[i].bits("Target", "child", 0) == unsigned(objects[i+1].id));
        CHECK(objects[i].bits("Target", "other", 0) == 5 && objects[i].bits("Target", "number", 0) == 3);
    }
    MUST(prepareProjectScene(project, members));
    MUST(prepareProjectScene(project, members));
    MUST(project.validate());
    MUST(NetworkAuthoring::validate(scene));
    CHECK(!Editor::automaticProjectScene(scene));
    CHECK(objects[1].components.empty());
    CHECK(NetworkAuthoring::find(objects[0], "NetworkSession"));
    for (const auto& object : objects) {
        if (object.id == 1) continue;
        CHECK(NetworkAuthoring::find(object, "NetworkIdentity"));
        for (auto key : {"position", "rotation", "scale"})
            CHECK(object.bits("NetworkTransform", key, 0) == 1);
        if (NetworkAuthoring::find(object, "PlayerInput")) {
            CHECK(object.bits("NetworkPrediction", "player", 0) == 1 + object.bits("PlayerInput", "player", 8));
            CHECK(object.bits("NetworkPrediction", "speed", 0) == 1);
        } else CHECK(!NetworkAuthoring::find(object, "NetworkPrediction"));
    }
}

static void authored() {
    Project project{{{"Play", {item(3, 2), item(2), item(1), item(5)}}}};
    auto& objects = project.scenes[0].objects;
    objects[1].components = {{"NetworkIdentity", {}}, {"NetworkPrefab", {}}};
    objects[3].components = {{"PlayerInput", {{"player", 0}}},
                             {"NetworkIdentity", {{"fields", 0, "PlayerInput.player"}}}};
    MUST(preparePlayerSlots(project, 2, members));
    MUST(prepareProjectScene(project, members));
    CHECK(objects.size() == 4 && objects[0].components.empty());
    CHECK(objects[1].components.size() == 2 && objects[2].components.empty());
    CHECK(objects[3].components.size() == 3 && objects[3].components.back().type == "NetworkSession");
    CHECK(NetworkAuthoring::selected(objects[3].components[1]) == "PlayerInput.player");
    objects[3].components.back().fields.push_back({"tickRate", 60});
    MUST(prepareProjectScene(project, members));
    CHECK(objects[3].bits("NetworkSession", "tickRate", 0) == 60);
    objects[2].components.push_back({"NetworkIdentity", {}});
    CHECK_ERROR(prepareProjectScene(project, members));
    objects[2].components.clear();
    objects[0].components.push_back({"NetworkSession", {}});
    CHECK_ERROR(prepareProjectScene(project));
}

static void lazyIndexes() {
    Project project{{{"Unused", {}}, {"Tiny", {item(9)}}, {"Active", {}}}};
    for (int i = 0; i < 42; ++i) {
        project.scenes[0].objects.push_back(item(i + 1));
        project.scenes[2].objects.push_back(item(10000 - 31 * i));
    }
    Authoring::SceneBuild<Authoring::LevelFormat> build;
    MUST(build.prepare(project, {}));
    {
        const auto& levels = build.levels();
        CHECK(!levels[1].sourceIndex && !levels[1].prepareSourceIndex());
        CHECK(levels[1].sourceSlot(9) == 0 && levels[1].sourceSlot(1) == 1);
        const auto copy = levels[2];
        CHECK(copy.sourceIndex && !copy.sourceIndex->ready());
        CHECK(copy.sourceSlot(0) == copy.count && !copy.sourceIndexBytes());
        CHECK(copy.sourceSlot(10000 - 31 * 17) == 17);
        CHECK(levels[2].sourceIndexBytes() == 64 * sizeof(unsigned));
        CHECK(levels[2].sourceSlot(123) == copy.count && levels[2].prepareSourceIndex());
        CHECK(levels[0].sourceIndex && !levels[0].sourceIndexBytes());
    }

    std::ranges::reverse(project.scenes[2].objects);
    MUST(build.prepare(project, {}));
    auto changed = build.levels()[2];
    CHECK(!changed.sourceIndexBytes());
    std::array<std::thread, 4> readers;
    for (auto& reader : readers)
        reader = std::thread([changed] {
            for (unsigned i = 0; i < changed.count; ++i)
                CHECK(changed.sourceSlot(10000 - 31 * i) == changed.count - 1 - i);
        });
    for (auto& reader : readers) reader.join();
    CHECK(build.levels()[2].sourceIndexBytes() == 64 * sizeof(unsigned));
    CHECK(!build.levels()[0].sourceIndexBytes());
}

static void limits() {
    Project empty;
    CHECK_ERROR(prepareProjectScene(empty));
    Project project{{{"Play", {item(1)}}, {"Other", {}}}};
    auto& extra = project.scenes[1].objects;
    CHECK_ERROR(prepareProjectScene(project));
    CHECK(project.scenes[0].objects[0].components.empty());
    for (unsigned i = 1; i <= NetworkSession::maxBytes / (3 * sizeof(Vec3)); ++i) extra.push_back(item(i));
    CHECK_ERROR(prepareProjectScene(project, members));
    extra.push_back(item(2000));
    CHECK_ERROR(prepareProjectScene(project));
    CHECK(project.scenes[0].objects[0].components.empty());
    extra.pop_back();
    MUST(prepareProjectScene(project));
    Authoring::SceneBuild<Authoring::LevelFormat> build;
    MUST(build.prepare(project, {}));
    CHECK(!build.levels()[0].sourceIndex);
    const auto& large = build.levels()[1];
    CHECK(large.sourceIndex && large.sourceSlot(2000) == large.count);
    for (unsigned i = 0; i < large.count; ++i) CHECK(large.sourceSlot(large.sourceIds[i]) == i);
}

static void snapshots() {
    namespace fs = std::filesystem;
    const auto dir = fs::temp_directory_path() /
        ("alpha-scene-snapshot-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    CHECK(fs::create_directory(dir));
    const auto path = dir / "scenes.json";
    Project project{{{"First", {item(1)}}, {"Second", {item(2)}}}};
    project.scenes.front().objects.front().components.push_back({"PlayerInput", {}});
    Authoring::SceneFiles editor;
    MUST(editor.save(path, project));
    auto snapshot = MUST(Authoring::SceneFiles::loadSnapshot<Project>(path, nullptr));
    Authoring::SceneFiles editing;
    const auto loaded = MUST(editing.load<Project>(path, nullptr));
    CHECK(MUST(serialize(loaded, "json")) == MUST(serialize(snapshot, "json")));
    CHECK(!editing.sourcePath("First").empty());
    auto reject = +[](const Project::Component&) -> Status { return fail("Invalid component"); };
    CHECK_ERROR(Authoring::SceneFiles::loadSnapshot<Project>(path, reject));
    CHECK_ERROR(Authoring::SceneFiles::loadSnapshot<Project>(path, nullptr, [](const fs::path&) -> Result<std::string> {
        return std::string{R"({"scenes":["scenes/../other.json"]})"};
    }));
    fs::remove_all(dir);
}

int main(int argc, char** argv) {
    snapshots();
    players();
    authored();
    lazyIndexes();
    limits();
    if (argc == 2) {
        Authoring::SceneFiles files;
        const std::filesystem::path path(argv[1]);
        auto project = MUST(files.load<Project>(path, nullptr));
        MUST(preparePlayerSlots(project, 2));
        MUST(prepareProjectScene(project));
        MUST(project.validate());
        Authoring::SceneBuild<Authoring::LevelFormat> build;
        MUST(build.prepare(project, path.parent_path()));
        for (const auto& scene : project.scenes) {
            MUST(NetworkAuthoring::validate(scene));
            std::printf("%s %zu objects\n", scene.name.c_str(), scene.objects.size());
        }
    }
}
