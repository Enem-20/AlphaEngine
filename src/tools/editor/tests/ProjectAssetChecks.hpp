#pragma once

#include "Project.hpp"
#include "AssetReferences.hpp"
#include "AssetAuditChecks.hpp"
#include "FileOperations.hpp"
#include "PreviewRegistry.hpp"
#include "ProjectAssets.hpp"
#include "ScriptInspector.hpp"
#if defined(_WIN32)
#include <handleapi.h>
#endif

namespace Editor {
inline Status checkDirectoryChange(AssetWatch& watch, const std::filesystem::path& path) {
    using namespace std::chrono;
#if defined(_WIN32)
    const auto base = floor<seconds>(system_clock::now()) - seconds(4);
    auto setTime = [&](milliseconds offset) {
        constexpr DWORD backupSemantics = 0x02000000;
        auto handle = CreateFileW(path.c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                  nullptr, OPEN_EXISTING, backupSemantics, nullptr);
        if (handle == INVALID_HANDLE_VALUE) return false;
        using Tick = duration<std::int64_t, std::ratio<1, 10000000>>;
        const auto ticks = duration_cast<Tick>(base + offset - sys_days{year{1601}/January/1}).count();
        FILETIME time{DWORD(ticks), DWORD(ticks >> 32)};
        const bool ok = SetFileTime(handle, nullptr, nullptr, &time);
        CloseHandle(handle);
        return ok;
    };
    if (!setTime(milliseconds(100))) return fail("Cannot set test directory modification time");
    AssetWatch recent;
    recent.reset();
    recent.track(path);
    if (!setTime(milliseconds(800)) || !recent.changed(steady_clock::now() + seconds(1)))
        return fail("Missed directory change within one second");
#else
    std::error_code ec;
    std::filesystem::last_write_time(path, std::filesystem::file_time_type::clock::now() - seconds(4), ec);
    if (ec) return fail(ec.message());
#endif
    if (!watch.changed(steady_clock::now() + seconds(1))) return fail("Did not observe a directory change");
    return {};
}

inline Status checkLiveAssetMoves(const std::filesystem::path& root) {
    namespace fs = std::filesystem;
    const auto assets = root / "assets";
    const auto mat = assets / "materials/Stone.mat", texture = assets / "textures/a.png";
    const auto panel = root / "src/ui/Card.lua", origin = assets / "origins/Sample.origin.json";
    const auto scene = assets / "scenes/Room.json", index = assets / "scenes.json";
    const auto target = assets / "materials/Tile.mat", stone = assets / "textures/stone.png";
    const auto hud = root / "src/ui/Hud.lua", other = assets / "origins/sub/Sample.origin.json";
    const auto room = assets / "scenes/sub/Room.json";
    std::error_code ec;
    for (const auto& path : {other, room})
        if (!fs::create_directories(path.parent_path(), ec)) return fail("Missing asset test directory");
    for (const auto& [file, bytes] : std::map<fs::path, std::string>{
            {texture, "test"}, {panel, "return {}"}, {mat, R"({"texture":"textures/a.png"})"},
            {origin, R"({"objects":[{"material":"materials/Stone.mat"}]})"}})
        if (auto status = writeDocumentFile(file, bytes); !status) return status;
    Document doc(index);
    doc.edit.scene().name = "Room";
    doc.edit.scene().append({"Box", "Rectangle", 1, 1, 2, 2, "#ffffff"});
    doc.edit.select({0}, 0);
    auto& box = *doc.edit.object();
    box.material = "materials/Stone.mat";
    box.origin = "Sample.origin.json";
    box.originOverrides = {"material:UI/Card.lua"};
    box.components.push_back({"UI/Card.lua", {{"sprite", 0, "textures/a.png"}}, "materials/Stone.mat"});
    if (auto status = doc.save(); !status) return status;
    if (auto bytes = doc.origin(box.origin); !bytes) return fail(bytes.error());
    doc.store("Move box");
    box.x = 8;
    auto edited = doc.edit;
    edited.object()->material.clear();
    edited.object()->components.clear();
    edited.object()->originOverrides.clear();
    edited.origins[box.origin] = R"({"draft":true,"material":"materials/Stone.mat"})";
    doc.applyOrigin(std::move(edited));
    auto revision = doc.history().head();
    ProjectTreeModel model(root);
    ScriptInspector script;
    script.browse(mat);
    auto change = [&] {
        const FileMoves::Entry moves[]{{panel, hud}, {mat, target}, {texture, stone}, {origin, other}, {scene, room}};
        return ProjectAssets::relocate(model, moves, doc, script,
            [](const auto&) { return false; }, [](const auto&) {});
    };
    script.replaceAll("{}");
    if (change() || !script.dirty() || fs::exists(target) || !fs::exists(mat))
        return fail("Overwrote an unsaved dependent asset");
    script.undo(false);
    auto original = readDocumentFile(scene);
    if (!original) return fail(original.error());
    if (auto status = writeDocumentFile(scene, *original + " "); !status) return status;
    if (change() || !fs::exists(scene) || fs::exists(room) || doc.edit.object()->origin != "Sample.origin.json")
        return fail("Relocation overwrote an external scene edit");
    if (auto status = writeDocumentFile(scene, *original); !status) return status;
    if (auto status = change(); !status) return status;
    if (!doc.dirty || doc.history().head() != revision || script.document().path != target || script.dirty() ||
        script.document().text != R"({"texture":"textures/stone.png"})" ||
        doc.edit.object()->origin != "sub/Sample.origin.json")
        return fail("Move broke open files or scene history");
    auto draft = doc.origin("sub/Sample.origin.json");
    if (!draft || !draft->contains("materials/Tile.mat") || !draft->contains("draft"))
        return fail("Move lost the Origin draft");
    auto check = [&] {
        auto* object = doc.edit.object();
        return object && object->material == "materials/Tile.mat" && object->origin == "sub/Sample.origin.json" &&
               object->components.size() == 1 && object->components[0].type == "UI/Hud.lua" &&
               object->components[0].fields.front().text == "textures/stone.png" &&
               object->components[0].material == object->material &&
               object->originOverrides == std::vector<std::string>{"material:UI/Hud.lua"};
    };
    doc.undo();
    if (!check() || doc.edit.object()->x != 8) return fail("Undo of Origin restored stale links");
    doc.undo();
    if (!check() || doc.edit.object()->x != 1 || doc.dirty) return fail("Undo of scene restored stale links");
    doc.undo(true);
    if (!check() || doc.edit.object()->x != 8) return fail("Redo restored stale links");
    doc.undo(true);
    if (auto status = doc.save(); !status) return status;
    if (auto status = doc.load(true); !status) return status;
    auto saved = readDocumentFile(other);
    if (!saved || *saved != *draft || fs::exists(scene) || !fs::exists(room) ||
        doc.edit.scene().objects[0].origin != "sub/Sample.origin.json")
        return fail("Save recreated old paths after relocation");
    AssetRegistry registry;
    if (auto status = registry.load(root); !status) return status;
    auto id = registry.id(stone);
    FileOperations files(model, [](auto) -> Status { return fail("Unexpected delete"); });
    auto available = [](const auto&) { return false; };
    auto transfer = [&](ProjectTreeModel& tree, FileMoves::Batch moves) {
        return ProjectAssets::relocate(tree, moves, doc, script, available, [](const auto&) {});
    };
    fs::path renamed;
    if (auto status = files.rename(stone, "paving.png", renamed, transfer); !status) return status;
    if (script.document().text != R"({"texture":"textures/paving.png"})")
        return fail("Rename left stale material references");
    Status result;
    std::vector<fs::path> moved;
    if (!files.moveEntries({renamed}, assets, available, [&](Status s) { result = std::move(s); },
                           transfer, [&](auto targets) { moved = std::move(targets); }))
        return result ? fail("Move failed without reporting an error") : result;
    if (auto status = registry.load(root); !status) return status;
    if (id.empty() || registry.resolve(id) != assets / "paving.png" ||
        moved != std::vector<fs::path>{registry.resolve(id)} || script.document().text != R"({"texture":"paving.png"})")
        return fail("File operations changed a GUID or lost its references");
    AssetWatch watch;
    auto synchronize = [&]() -> Status {
        AssetMovePlan plan;
        AssetRegistry next;
        if (auto status = plan.inspect(root, next, {}, &watch); !status) return status;
        return ProjectAssets::apply(model, plan, doc, script, available, [](const auto&) {});
    };
    if (auto status = synchronize(); !status) return status;
    doc.store("Move after reload");
    doc.edit.scene().objects[0].x = 42;
    const auto external = assets / "materials/Paving.mat", renamedOrigin = assets / "origins/Stone.origin.json";
    const auto unchanged = readDocumentFile(root / "asset-guids.json");
    script.replaceAll("{}");
    fs::rename(target, external, ec);
    if (ec) return fail(ec.message());
    fs::rename(assets / "paving.png", stone, ec);
    if (ec) return fail(ec.message());
    fs::rename(other, renamedOrigin, ec);
    if (ec) return fail(ec.message());
    if (auto status = checkDirectoryChange(watch, assets / "materials"); !status) return status;
    if (synchronize() || !script.dirty() || fs::exists(target) || !fs::exists(external) ||
        readDocumentFile(root / "asset-guids.json") != unchanged)
        return fail("A dirty editor document did not block external reference updates");
    script.undo(false);
    if (auto status = synchronize(); !status) return status;
    if (script.document().path != external || script.document().text != R"({"texture":"textures/stone.png"})" ||
        !doc.dirty || doc.edit.scene().objects[0].origin != "Stone.origin.json")
        return fail("External move failed to update live asset references");
    doc.undo();
    if (doc.edit.scene().objects[0].origin != "Stone.origin.json" || doc.edit.scene().objects[0].x == 42)
        return fail("Undo restored the previous external asset name");
    doc.undo(true);
    if (auto status = doc.save(); !status) return status;
    if (auto status = doc.load(true); !status) return status;
    if (doc.edit.scene().objects[0].x != 42 || doc.edit.scene().objects[0].origin != "Stone.origin.json" ||
        fs::exists(other) || fs::exists(target))
        return fail("Saving after an external move recreated an obsolete file");
    return {};
}

struct PreviewRegistryChecks {
    struct Inventory {
        static constexpr auto path = "ui/inventory/Main.ui.json";
        int selected{};
    };
    struct Pause {
        static constexpr auto path = "ui/pause/Main.ui.json";
        int selected{};
    };

    static Status check(const std::filesystem::path& root) {
        PreviewRegistry<Inventory, Pause> panels(root);
        const auto inventory = root / "assets" / Inventory::path;
        const auto pause = root / "assets" / Pause::path;
        const auto unknown = root / "assets/ui/other/Main.ui.json";
        if (panels.first() != inventory || !panels.contains(inventory) || !panels.contains(pause) ||
            panels.contains(unknown)) return fail("Preview registry selected the wrong source");
        auto select = [&](const auto& file, std::string_view expected, int before, int after) {
            bool matched{};
            return panels.visit(file, [&](auto& panel) {
                matched = panel.path == expected && panel.selected == before;
                panel.selected = after;
            }) && matched;
        };
        if (!select(inventory, Inventory::path, 0, 7) || !select(pause, Pause::path, 0, 3))
            return fail("Preview registry did not select independent panels");
        const auto alias = root / "assets/ui/./pause/../inventory/Main.ui.json";
        if (!panels.contains(alias) || !select(alias, Inventory::path, 7, 7))
            return fail("Alternate preview path lost the panel or its state");
        bool invoked{};
        auto unexpected = [&](auto&) { invoked = true; };
        if (panels.visit(unknown, unexpected) || invoked) return fail("Unknown preview invoked a panel");
        if (!select(inventory, Inventory::path, 7, 2) || !select(pause, Pause::path, 3, 5))
            return fail("Switching previews lost panel state");
        PreviewRegistry<Inventory, Pause> other(root / "other");
        if (other.contains(inventory) || other.first() != root / "other/assets" / Inventory::path)
            return fail("Preview registry reused another project's paths");
        PreviewRegistry<> empty(root);
        if (!empty.first().empty() || empty.contains(pause) || empty.visit(pause, unexpected) || invoked)
            return fail("Empty preview registry accepted a panel");
        return {};
    }
};

inline Status checkSceneRollback(const std::filesystem::path& root) {
    const auto index = root / "scenes.json";
    const auto a = root / "scenes/A.json", b = root / "scenes/B.json", z = root / "scenes/Z.json";
    Document doc(index);
    doc.edit.data.scenes = {{"A", {}}, {"Z", {}}};
    if (auto status = doc.save(); !status) return status;
    if (auto status = doc.load(); !status) return status;
    const auto before = readDocumentFile(index), first = readDocumentFile(a), last = readDocumentFile(z);
    if (!before || !first || !last) return fail("Missing transaction inputs");
    const std::string name = "Hero.origin.json";
    const auto origin = doc.originFile(name);
    if (auto status = writeDocumentFile(origin, *first); !status) return status;
    if (auto bytes = doc.origin(name); !bytes) return fail(bytes.error());
    doc.store();
    doc.edit.origins[name] = *last;
    doc.edit.scene().unitScale = 2;
    doc.edit.data.scenes.back().unitScale = 3;
    doc.edit.data.scenes.push_back({"B", {}});
    struct Conflict {
        std::filesystem::path path;
        bool injected{};
        std::size_t restored{};
    } conflict{z};
    auto inject = [](void* data, ProjectChangePhase phase, std::size_t count, std::size_t) {
        auto& state = *static_cast<Conflict*>(data);
        if (phase == ProjectChangePhase::Write && count == 3)
            state.injected = bool(writeDocumentFile(state.path, "external edit"));
        if (phase == ProjectChangePhase::Rollback) state.restored = count;
    };
    if (doc.save(inject, &conflict) || !conflict.injected || conflict.restored != 3 || !doc.dirty ||
        readDocumentFile(index) != before || readDocumentFile(origin) != first || readDocumentFile(a) != first ||
        std::filesystem::exists(b) || readDocumentFile(z) != "external edit" || doc.origin(name) != last)
        return fail("Partial scene save or lost Origin draft after conflict");
    if (auto status = writeDocumentFile(z, *last); !status) return status;
    if (auto status = doc.save(); !status) return status;
    if (doc.dirty || readDocumentFile(origin) != last || !doc.load() || doc.edit.data.scenes.size() != 3 ||
        doc.edit.scene().unitScale != 2 || doc.edit.data.scenes[1].unitScale != 3)
        return fail("Retry did not save all scenes and Origin");
    return {};
}

inline Status checkAssetReferences(const std::filesystem::path& root) {
    namespace fs = std::filesystem;
    const auto assets = root / "assets";
    const auto image = assets / "textures/leaf.png", material = assets / "materials/tree.mat";
    const auto unused = assets / "textures/leaf.png.bak";
    const auto screen = root / "src/ui/Hud.lua", style = assets / "ui/styles/Leaf.style.json";
    const auto origin = assets / "origins/Oak.origin.json", script = root / "src/scripts/lua/Water.lua";
    const auto modelAsset = assets / "models/Oak.obj";
    for (const auto& file : {image, unused, screen, script, modelAsset})
        if (auto status = writeDocumentFile(file, ""); !status) return status;
    if (auto status = writeDocumentFile(style, R"({"name":"Leaf","palettes":{"Summer":{}}})"); !status) return status;
    if (auto status = writeDocumentFile(origin, R"({"objects":[{"model":"models/Oak.obj"}]})"); !status) return status;
    if (auto status = writeDocumentFile(material, R"({"texture":"textures/leaf.png"})"); !status) return status;
    Selection edit;
    auto& tree = edit.scene().objects.emplace_back();
    tree.material = "materials/tree.mat";
    tree.origin = "Oak.origin.json";
    tree.components.push_back({"UI/Hud.lua"});
    tree.components.push_back({"Lua/Water.lua"});
    std::map<fs::path, std::string> drafts{{assets / "Hud.ui.json", R"({"$style":"ui/styles/Leaf.style.json"})"}};
    auto check = [&](std::span<const fs::path> paths) { return AssetReferences{}.check(root, paths, edit, drafts); };
    ProjectTreeModel model(root);
    model.expand(assets);
    model.expand(image.parent_path());
    model.update();
    FileOperations ops(model, check);
    auto reject = [&](const fs::path& path, std::string_view source) {
        auto result = check({&path, 1});
        return !result && result.error().contains(source) && fs::exists(path);
    };
    if (!reject(image, "assets/materials/tree.mat") || !reject(image.parent_path(), "assets/materials/tree.mat") ||
        !reject(material, "scene Untitled") || !reject(screen, "scene Untitled") || !reject(style, "assets/Hud.ui.json") ||
        !reject(script, "scene Untitled") || !reject(origin, "scene Untitled") || !reject(modelAsset, "Oak.origin.json"))
        return fail("Delete did not identify a dependent scene, material or draft");
    drafts.clear();
    if (auto status = writeDocumentFile(screen, "ui:mount(Canvas{theme='Leaf_Summer'})"); !status) return status;
    if (!reject(style, "src/ui/Hud.lua")) return fail("Missed palette dependency in Lua");
    Status result;
    auto report = [&](Status value) { result = std::move(value); };
    auto unlocked = [](const auto&) { return false; };
    auto ignore = [](const auto&) {};
    ops.remove({unused, image}, unlocked, report, [](const auto&) -> Status { return {}; }, ignore);
    if (result || !result.error().contains("tree.mat") || !fs::exists(unused) || !fs::exists(image))
        return fail("Deleted part of a protected selection");
    if (auto status = check({&unused, 1}); !status) return status;
    if (auto status = writeDocumentFile(material, "{}"); !status) return status;
    tree.components.back().fields.push_back({"texture", 0, "textures/leaf.png"});
    if (!reject(image, "scene Untitled")) return fail("Missed unsaved component asset reference");
    tree.components.back().fields.clear();
    if (auto status = check({&image, 1}); !status) return status;
    return checkAssetAudit(root / "audit");
}
}
