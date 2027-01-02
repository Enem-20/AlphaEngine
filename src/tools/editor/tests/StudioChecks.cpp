#include "StudioChecks.hpp"
#include "DocumentSession.hpp"
#include "AnimationChecks.hpp"
#include "AudioChecks.hpp"
#include "DataStudio.hpp"
#include "BehaviorStudio.hpp"
#include "BehaviorChecks.hpp"
#include "EffectStudio.hpp"
#include "LiveReload.hpp"
#include "LivePanelSourcesChecks.hpp"
#include "ShaderGraphChecks.hpp"
#include "StudioTabs.hpp"
#include "SpriteEditor.hpp"
#include "WorldChecks.hpp"
#include "TerrainChecks.hpp"
#include "VersionChecks.hpp"
#include "RecentProjectChecks.hpp"
#include "ProjectLaunchChecks.hpp"

namespace Editor {
namespace {
Status checkDataStudio(const std::filesystem::path& root, Surface& ui) {
    std::error_code ec;
    std::filesystem::create_directories(root/"assets/data",ec);
    std::filesystem::create_directories(root/"build",ec);
    if (ec) return fail("Cannot create table test directory");
    const auto path = root/"assets/data/Sample.table.json";
    if (auto s=writeDocumentFile(path,R"([{"hp":10}])"); !s) return s;
    StudioFiles files;
    DataStudio tool;
    if (auto s=tool.open(root,path,files); !s) return s;
    auto click = [&](int x,int y,std::vector<TextInput::Input> events = {}) {
        ui.begin(nullptr);
        ui.mouse = {.x=float(x),.y=float(y),.pressed=x>0,.inside=true};
        tool.draw(ui,events,nullptr,0.f);
    };
    click(60,ui.height-33);
    click(0,0,{{{},"5"}});
    if (!tool.dirty()) return fail("Table editing did not keep the pending value");
    click(ui.width-145,ui.height-33);
    click(ui.width-85,54);
    auto result = readDocumentFile(path);
    if (tool.dirty() || !result || !result->contains("105")) return fail("Table editor failed to persist a typed value");
    click(18+(ui.width-120)/4,18);
    click(25+(ui.width-24)/2,56);
    click(ui.width-85,54);
    click(ui.width-80,114);
    auto rom = readDocumentFile(root/"build/Timeline.sequence.hpp");
    if (tool.dirty() || !rom || !rom->contains("static_assert(sequence.valid())"))
        return fail("Sequence preview or header export failed");
    click(331,178);
    click(502,147);
    click(432,178);
    click(ui.width-85,54);
    auto sequence=readDocumentFile(root/"assets/sequences/Timeline.sequence.json");
    DataSheet timeline;
    if (tool.dirty() || !sequence || !timeline.read(*sequence,DataSheet::Kind::Sequence) ||
        timeline.tracks.size()!=2 || timeline.tracks[1].channel!=Cue::CameraX || timeline.keys.size()!=4)
        return fail("Failed to add a camera track and a key using the timeline");
    ui.begin(nullptr);
    return ui.finish();
}
Status checkProjectFiles(const std::filesystem::path& root) {
    using Path = std::filesystem::path;
    const auto path = root / "storage.lua";
    if (auto status = writeDocumentFile(path, "disk"); !status) return status;
    auto draft = workspaceFiles();
    draft.read = [](const Path&) -> Result<std::string> { return "draft"; };
    draft.access = [](const Path&) { return SaveCheckout{.state=SaveState::Draft, .localSave=true}; };
    draft.drafted = [](const Path&) { return true; };
    draft.publish = [](const Path&, std::span<const ProjectChange> changes, ProjectChangeDirection,
                       std::stop_token, ProjectProgress, void*) -> Status {
        if (changes.size()!=1 || changes[0].before!="draft" || changes[0].after!="new draft")
            return fail("Wrong revision in draft transaction");
        return {};
    };
    StudioFiles files;
    files.provider = &draft;
    StudioDocument<std::string> asset;
    asset.files = &files;
    if (auto s = asset.open(root, path, {}, "", "", [](const auto& text) -> Result<std::string> {
        return text;
    }); !s) return s;
    if (asset.value != "draft") return fail("Studio ignored the project reader");
    asset.value = "new draft";
    if (auto s = asset.commit(asset.value); !s) return s;
    if (files.nextDraft() != path || asset.dirty()) return fail("Studio lost the draft after commit");

    DocumentSession session;
    session.current().provider = &draft;
    if (auto s = session.open(path, false); !s) return s;
    session.current().replace("new ");
    if (auto s = session.save(); !s) return s;
    if (session.current().dirty() || readDocumentFile(path) != "disk")
        return fail("Local draft escaped the file provider");
    return {};
}
Status effects(const std::filesystem::path& root) {
    ParticleEmitter spec;
    ParticlePool<8> pool;
    pool.restart(spec);
    if (pool.size() != 8) return fail("Failed to cap particle burst");
    auto sample = [&] {
        std::vector<float> values;
        pool.visit(spec, [&](float x, float y, float size, unsigned) {
            values.insert(values.end(), {x, y, size});
            return true;
        });
        return values;
    };
    pool.update(spec, .25f);
    auto first = sample();
    pool.restart(spec);
    pool.update(spec, .25f);
    if (sample() != first || first.size() != 24) return fail("Particle seed did not reproduce the same motion");
    pool.update(spec, 1.f, false);
    if (pool.size()) return fail("Expired particles survived");
    StudioDocument<ParticleFile::Layers> asset;
    if (auto s = asset.open(root, {}, "assets/effects", "Effect", ".fx.json", ParticleFile::parse); !s) return s;
    asset.value.emplace_back();
    if (auto s = asset.commit(ParticleFile::encode(asset.value)); !s) return s;
    auto loaded = ParticleFile::load(asset.file);
    if (!loaded || *loaded != asset.value || asset.dirty() || ParticleFile::parse(R"({"emitters":[{}]})"))
        return fail("Invalid particle file roundtrip");
    asset.checkpoint();
    asset.value[0].gravity = 0;
    if (!asset.dirty() || !asset.undo() || asset.dirty() || !asset.undo(true) || asset.value[0].gravity != 0)
        return fail("Broken asset undo history");
    if (!writeDocumentFile(asset.file, "external") || asset.commit(ParticleFile::encode(asset.value)) ||
        readDocumentFile(asset.file).value_or("") != "external")
        return fail("Overwrote changed emitter");
    struct Resource {
        std::string bytes;
    };
    struct Pack {
        Pack& resources() { return *this; }
        Result<Resource> readResource(const std::string&) {
            return Resource{ParticleFile::encode({ParticleEmitter{}}).value()};
        }
    } pack;
    auto fromPack = ParticleFile::load(pack, "effects/Effect1.fx.json");
    if (!fromPack || fromPack->size() != 1 || fromPack->front() != ParticleEmitter{})
        return fail("Particle file not loaded from the game's resource store");
    return {};
}

Status checkStudioAccess(const std::filesystem::path& base, Surface& ui, Runtime& runtime) {
    using Vcs::OfflineEdits;
    auto root = base / "game";
    auto path = root / "src/systems/Locked.ecs.json";
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    Behavior::Graph graph;
    graph.nodes = {{Behavior::Constant}};
    auto bytes = graph.encode();
    if (ec || !bytes || !writeDocumentFile(path, *bytes)) return fail("Failed to prepare a protected ECS graph");
    struct Restore {
        std::filesystem::path previous;
        ~Restore() {
            OfflineEdits::release();
            project.root = std::move(previous);
        }
    } restore{std::exchange(project.root, root)};
    if (auto s = OfflineEdits::set(root, true, base / "cache"); !s) return s;
    {
        SpriteEditor sprite;
        sprite.open("ui/test.png", 32, 16);
        const auto assets = root / "assets";
        const std::string key = "materials/sprites/Local.mat";
        const auto meta = SpriteData::metadata(key);
        std::filesystem::create_directories((assets / key).parent_path(), ec);
        auto material = Authoring::SpriteFiles<SpriteClip>::encode(sprite.texture, 32, 16, sprite.region());
        auto settings = SpriteData::encode(sprite.clip());
        if (ec || !material || !settings || !writeDocumentFile(assets / key, *material) ||
            !writeDocumentFile(assets / meta, *settings)) return fail("Failed to prepare a sprite draft");
        Material paint;
        paint.texture = sprite.texture;
        paint.scaleU = paint.scaleV = 1;
        if (!sprite.restore(key, paint, *material, assets) ||
            !sprite.edit("Pivot X", "0.25")) return fail("Failed to edit a sprite locally");
        auto result = sprite.save(assets, base / "mirrors", [](const auto&) { return false; },
                                  [](const auto&) -> Status { return fail("Unexpected build mirror update"); });
        if (!result || !OfflineEdits::drafted(assets / meta) || readDocumentFile(assets / key) != material ||
            readDocumentFile(assets / meta) != settings || std::filesystem::exists(base / "mirrors"))
            return fail("A sprite metadata draft touched working files or build mirrors");
        sprite.open("ui/test.png", 32, 16);
        if (!sprite.restore(key, paint, *material, assets) || sprite.settings().pivotX != 250)
            return fail("Reopening a sprite ignored its metadata draft");
    }
    StudioHost host;
    GameFrame frame;
    auto click = [&](int x, int y) {
        ui.begin(nullptr);
        ui.mouse = {.x=float(x), .y=float(y), .pressed=true, .inside=true};
        ui.gestures.pressed = LeftButton;
        host.draw(ui, {}, nullptr, 0, frame);
    };
    if (auto s = host.open("BehaviorStudio", path, {}, {}); !s) return s;
    click(190, 64); // Add constant while Perforce is still checking.
    if (!host.dirty() || !OfflineEdits::editable(path) || OfflineEdits::drafted(path) || !host.takeCheckout().empty())
        return fail("Opening or typing in a graph waited for checkout or wrote the file");
    click(ui.width-54, ui.height-16);
    if (host.takeCheckout() != path || !host.takeCheckout().empty() || !host.dirty())
        return fail("Graph checkout must preserve the current edit");
    if (auto s = OfflineEdits::confirmOpened(path); !s) return s;
    OfflineEdits::invalidate(path);
    click(ui.width-44, 15);
    if (!host.active()) return fail("Loss of checkout discarded an unsaved graph");
    click(470, 20); // Discard
    if (host.active() || readDocumentFile(path).value_or("") != *bytes)
        return fail("Discarding a local graph changed the working file");
    if (auto s = OfflineEdits::confirmOpened(path); !s) return s;
    const auto second = path.parent_path() / "Other.ecs.json";
    if (auto result = writeDocumentFile(second, *bytes); !result) return result;
    if (auto s = OfflineEdits::confirmOpened(second); !s) return s;
    StudioTabs tabs;
    auto press = [&](int x, int y, bool blocked = false, bool valid = true) -> Status {
        ui.begin(nullptr);
        ui.mouse = {.x=float(x), .y=float(y < 0 ? ui.height - 16 : y), .pressed=true, .inside=true};
        ui.gestures.pressed = LeftButton;
        if (auto status = tabs.begin(ui, runtime, 0, blocked, [&] { return valid; }); !status) return status;
        if (tabs.active()) tabs.draw(ui, {}, nullptr, 0, frame, &runtime);
        return {};
    };
    if (auto result = tabs.open("BehaviorStudio", path, {}, {}); !result) return result;
    if (!press(190,64) || !tabs.dirty() || !press(32,-1,true) || !tabs.active() ||
        !press(32,-1) || tabs.active() || !tabs.owns(path) || !press(155,-1,false,false) || tabs.active())
        return fail("Studio tab bypassed a modal, discarded a draft or left an invalid field");
    if (auto result = tabs.open("BehaviorStudio", second, {}, {}); !result) return result;
    if (tabs.dirty() || !press(155,-1) || !tabs.dirty() || !press(310,-1) || tabs.dirty() ||
        !tabs.open("BehaviorStudio", path, {}, {}) || !tabs.dirty() || readDocumentFile(path).value_or("") != *bytes)
        return fail("Switching or reopening graph tabs lost or cross-applied a draft");
    if (!tabs.place("tool:1", true) || tabs.active() || !tabs.dirty("tool:1") ||
        !tabs.open("BehaviorStudio", path, {}, {}) || tabs.takeRequest() != "tool:1" || tabs.active())
        return fail("Reopening a docked graph did not focus the same document");
    ui.begin(nullptr);
    tabs.drawPanel("tool:1", ui, {10,50,330,260}, {}, nullptr, 0, runtime);
    if (!tabs.place("tool:1", false, "tool:2") || !tabs.dirty() || !press(310,-1) || tabs.dirty() ||
        !press(155,-1) || !tabs.dirty() || readDocumentFile(path).value_or("") != *bytes)
        return fail("Moving between an embedded panel and Workspace lost a draft or tab position");
    const auto dialogue = root / "assets/dialogues/en.json";
    const auto locale = root / "assets/dialogues/fr.json";
    std::filesystem::create_directories(dialogue.parent_path(), ec);
    constexpr auto text = R"({"characters":[{"id":"p","name":"P"}],"nodes":[
        {"id":"a","characterId":"p","sentences":["Hello"],"nextId":null,"options":[]}]})";
    if (ec || !writeDocumentFile(dialogue, text) || !writeDocumentFile(locale, text) ||
        !writeDocumentFile(root / "assets/dialogue.json",
                           R"({"entry":"a","locales":["dialogues/en.json","dialogues/fr.json"]})"))
        return fail("Failed to prepare a dialogue tab");
    if (!StudioHost::handles("DialogueStudio") || !StudioHost::command(dialogue).empty() ||
        host.open("DialogueStudio", dialogue, {}, [](const auto&) { return true; }))
        return fail("Dialogue tab bypassed an unsaved workspace draft");
    bool conflict = false;
    auto openDialogue = [&] {
        return host.open("DialogueStudio", dialogue, {}, [&](const auto& path) {
            return conflict && path == locale;
        });
    };
    if (auto s = openDialogue(); !s) return s;
    ui.begin(nullptr); // Restore the full viewport after the tab strip.
    const int inspector = ui.width - std::clamp(ui.width / 3, 385, 650);
    click(inspector-54, ui.height-37);
    if (host.takeCheckout() != dialogue) return fail("Checkout at the bottom of the dialogue graph missed its file");
    if (host.dirty() || host.editPath() != dialogue || !OfflineEdits::editable(dialogue) || OfflineEdits::drafted(dialogue))
        return fail("Dialogue tab blocked editing or saved before the first edit");
    std::string previous = text;
    for (int i = 0; i < 2; ++i) {
        if (i) {
            if (auto s = openDialogue(); !s) return s;
        }
        click(176, 55); // Add node
        click(inspector + 22, 80);
        auto current = OfflineEdits::read(dialogue);
        auto translated = OfflineEdits::read(locale);
        if (host.dirty() || !current || !translated || *current == previous || *translated == text ||
            !OfflineEdits::drafted(dialogue) || !OfflineEdits::drafted(locale) ||
            readDocumentFile(dialogue).value_or("") != text || readDocumentFile(locale).value_or("") != text)
            return fail("The dialogue draft and linked locale did not persist independently of the working files");
        previous = std::move(*current);
        (void)host.changes();
        click(ui.width-52, 20);
        if (host.active()) return fail("Saved local dialogue draft remained dirty");
    }
    OfflineEdits::release();
    if (auto s = openDialogue(); !s) return s;
    click(176, 55); // Add node
    if (!host.dirty()) return fail("Dialogue tab did not retain its graph edits");
    click(ui.width-52, 20);
    if (!host.active()) return fail("Closing a dialogue tab lost unsaved edits");
    click(434, 22); // Cancel
    conflict = true;
    click(inspector + 22, 80); // Save with a conflicting workspace draft
    if (!host.dirty() || !host.changes().empty() || readDocumentFile(dialogue).value_or("") != text ||
        readDocumentFile(locale).value_or("") != text)
        return fail("Dialogue tab overwrote another draft");
    conflict = false;
    click(inspector + 22, 80);
    auto changed = host.changes();
    if (host.dirty() || !changed.contains(dialogue) || !changed.contains(locale) ||
        readDocumentFile(dialogue).value_or("") == text || readDocumentFile(locale).value_or("") == text)
        return fail("Dialogue tab did not save or report all changed locales");
    click(ui.width-52, 20);
    if (host.active()) return fail("Clean dialogue tab did not close");
    ui.begin(nullptr);
    return {};
}

Status behaviors(const std::filesystem::path& root, Surface& ui) {
    using namespace Behavior;
    ComponentSource source;
    source.value.type = "Stats";
    source.path = "src/components/Stats.hpp";
    source.numbers = {{"hp", 0, 2e9, true}, {"power", -1e8, 1e8, false}, {"bad()"}};
    auto fields = reflect({&source, 1});
    if (fields.size() != 2) return fail("Incorrect behavior field catalog");
    Graph g;
    g.nodes = {{Read, 0, 0, {-1, -1, -1}, "Stats.hp"},
               {Seconds},
               {Multiply, 1, 1, {0, 1, -1}},
               {Write, 2, 2, {2, -1, -1}, "Stats.power"}};
    auto data = g.encode();
    if (!data || Graph::parse(*data).value_or(Graph{}) != g) return fail("Failed to load ECS graph");
    auto code = Compiler::generate(g, fields, "Apply");
    if (!code || !code->contains("double(c_Stats.hp)") || !code->contains("if (!Alpha::Engine::Levels::assign") ||
        !code->contains("ComponentMatch::All") || Compiler::generate(g, fields, "../x"))
        return fail("Invalid ECS generator");
    g.nodes[2].inputs[1] = 2;
    if (g.order()) return fail("Accepted cycle in ECS graph");
    g.erase(2);
    if (g.order() || g.nodes.back().inputs[0] != -1) return fail("ECS delete kept a dangling input");
    StudioFiles files;
    BehaviorStudio editor;
    if (auto s = editor.open(root, {}, {&source, 1}, &files); !s) return s;
    files.modified = [](const auto& file) { return file.extension() == ".hpp"; };
    auto path = root / "src/systems/Behavior1.ecs.json";
    if (editor.save() || !files.changes.empty() || std::filesystem::exists(path))
        return fail("Graph saved over an open component draft");
    files.modified = {};
    if (auto s = editor.save(); !s) return s;
    auto header = root / "src/systems/Behavior1System.hpp";
    if (!files.changes.contains(path) || !files.changes.contains(header) || editor.dirty())
        return fail("Graph and system were not saved together");
    auto click = [&](int x, int y, bool right=false) {
        ui.begin(nullptr);
        ui.mouse = {.x=float(x), .y=float(y), .pressed=!right, .inside=true};
        ui.gestures.pressed = right ? RightButton : LeftButton;
        editor.draw(ui, {}, nullptr, 0);
    };
    click(298,199,true); // Wire from Read to Write
    click(310,211);
    if (!editor.dirty() || editor.save()) return fail("ECS wire menu missed the connected input");
    click(610,240,true);
    click(245,18); // Outside click dismisses the menu without pressing Undo.
    if (!editor.dirty()) return fail("ECS menu click reached the toolbar");
    click(245,18);
    if (editor.dirty()) return fail("ECS menu disconnect was not one undo step");
    click(610,240,true);
    click(625,252);
    click(855,274);
    if (!editor.dirty()) return fail("ECS menu did not insert a constant");
    click(245,18);
    if (editor.dirty()) return fail("ECS menu insertion was not one undo step");
    ui.begin(nullptr);
    BehaviorStudio next;
    if (auto s = next.open(root, path, {&source, 1}); !s) return s;
    if (!next.save() || !writeDocumentFile(header, "manual") || next.save() ||
        readDocumentFile(header).value_or("") != "manual")
        return fail("Graph overwrote modified C++");
    return {};
}

Status reloadDependencies(const std::filesystem::path& fixture) {
    namespace fs = std::filesystem;
    const auto root = fixture / "game", build = root / "build/native", other = fixture / "other";
    constexpr auto manifest = "scene-code/import/dependencies.txt";
    constexpr auto model = "assets/characters/hero.gltf";
    constexpr auto buffer = "assets/characters/hero.bin";
    constexpr auto unrelated = "assets/characters/other.bin";
    std::error_code ec;
    for (const auto& file : {root / model, build / manifest, other / manifest}) {
        fs::create_directories(file.parent_path(), ec);
        if (ec) return fail("Cannot prepare import dependency fixture");
    }
    for (const auto& file : {root / model, root / buffer, root / unrelated, other / "secret.bin"})
        if (auto s = writeDocumentFile(file, "initial"); !s) return s;
    if (auto s = writeDocumentFile(other / manifest, unrelated); !s) return s;
    auto ordinary = [&](const fs::path& folder) {
        auto scan = LiveReload::scan(root, folder);
        return scan && scan->size() == 1 && scan->contains(model);
    };
    if (!ordinary(build) || !ordinary(other)) return fail("Read import metadata outside the project");
    fs::create_directory_symlink(other, root / "build/redirect", ec);
    if (!ec && !ordinary(root / "build/redirect")) return fail("Read linked import directory");
    fs::create_directory_symlink(other, root / "assets/redirect", ec);
    fs::create_symlink(other / "secret.bin", root / "assets/linked.bin", ec);
    if (auto s = writeDocumentFile(build / manifest,
            "assets/characters/hero.gltf\r\nassets/characters/hero.bin\n"
            "assets/redirect/secret.bin\nassets/linked.bin\nassets/../../other/secret.bin\n"
            "assets/characters/../characters/other.bin\n../other/secret.bin\n"); !s) return s;
    auto initial = LiveReload::scan(root, build);
    if (!initial || initial->size() != 2 || !initial->contains(model) || !initial->contains(buffer))
        return fail("Wrong import dependency scope");
    LiveReload::Changes changes;
    changes.observe(*initial);
    auto changed = [&](std::string_view path) {
        auto next = LiveReload::scan(root, build);
        if (!next) return false;
        changes.pending = {};
        changes.observe(*next);
        if (changes.pending.code || changes.pending.imports || !changes.pending.assets.empty()) return false;
        changes.observe(std::move(*next));
        return changes.pending.code && changes.pending.imports && changes.pending.requiresModuleBuild() &&
               changes.pending.assets == std::set<std::string>{std::string(path.substr(7))};
    };
    if (!writeDocumentFile(root / buffer, "buffer changed") || !changed(buffer) ||
        !writeDocumentFile(root / model, "model changed") || !changed(model) ||
        !fs::remove(root / buffer, ec) || !changed(buffer))
        return fail("External buffer or skin did not trigger a settled import");
    if (!fs::remove(build / manifest, ec)) return fail("Cannot remove test dependencies");
    fs::create_symlink(other / manifest, build / manifest, ec);
    if (!ordinary(build)) return fail("Read linked import manifest");
    auto reset = LiveReload::scan(root, build);
    if (!reset) return fail("Missing ordinary asset scan");
    changes.pending = {};
    changes.observe(*reset);
    changes.observe(std::move(*reset));
    if (changes.pending.code || !changes.pending.assets.empty())
        return fail("Changing only the manifest retriggered a model build");
    return {};
}

Status reload(const std::filesystem::path& root) {
    LiveReload::Changes changes;
    LiveReload::Files files;
    files["src/components/X.cpp"].bytes = 7;
    files["assets/a.png"].bytes = 1;
    changes.observe(files);
    files["src/components/X.cpp"].bytes = 10;
    files["assets/a.png"].bytes = 2;
    changes.observe(files);
    if (changes.pending.code || !changes.pending.assets.empty()) return fail("Reloaded a partial write");
    files["assets/a.png"].bytes = 3;
    changes.observe(files);
    if (!changes.pending.code || !changes.pending.assets.empty()) return fail("Unrelated file delayed C++ reload");
    changes.pending = {};
    changes.observe(files);
    if (changes.pending.code || !changes.pending.assets.contains("a.png")) return fail("Missing settled texture");
    changes.pending = {};
    files.clear();
    changes.observe(files);
    changes.observe(files);
    if (!changes.pending.code || !changes.pending.assets.contains("a.png")) return fail("Missed resource removal");
    changes.pending = {};
    constexpr auto behaviour = "src/scripts/lua/npc.lua";
    constexpr auto hud = "src/ui.lua";
    constexpr auto menu = "src/ui/Pause.json";
    constexpr auto panel = "assets/ui/Help.ui.json";
    constexpr auto style = "assets/ui/styles/Day.style.json";
    const std::set<std::string> sources{behaviour, hud, menu, panel, style};
    for (const auto& key : sources) files[key].bytes = 1;
    files["src/ui/Panel.lua"].bytes = 2;
    changes.observe(files);
    files["src/ui/Panel.lua"].bytes = 5;
    changes.observe(files);
    if (changes.pending.code || changes.pending.sources != sources) return fail("Play sources triggered a module build");
    changes.pending = {};
    changes.observe(files);
    if (changes.pending.sources != std::set<std::string>{"src/ui/Panel.lua"}) return fail("Partial UI source reload");
    changes.pending = {};
    files.erase(behaviour);
    changes.observe(files);
    changes.observe(files);
    if (!changes.pending.sources.contains(behaviour) || changes.pending.code) return fail("Missed script removal");

    changes.pending = {};
    files["src/systems/Pulse.ecs.json"].bytes = 10;
    changes.observe(files);
    changes.observe(files);
    if (!changes.pending.code) return fail("Graph addition did not rebuild the module");
    changes.pending = {};
    files.erase("src/systems/Pulse.ecs.json");
    changes.observe(files);
    changes.observe(files);
    if (!changes.pending.code) return fail("Removed graph left a stale system");
    LiveReload watcher;
    for (auto key : {behaviour, hud, menu, panel, style, "include/Test.hpp", "src/systems/Pulse.ecs.json", "src/ignored.json", "editor/ui.lua"}) {
        std::error_code ec;
        std::filesystem::create_directories((root / key).parent_path(), ec);
        if (ec) return fail(ec.message());
        if (auto status = writeDocumentFile(root / key, "saved"); !status) return status;
        watcher.saved(root, root / key);
    }
    auto scanned = LiveReload::scan(root);
    if (!scanned || scanned->size() != sources.size() + 2 ||
        !scanned->contains("src/systems/Pulse.ecs.json") || !scanned->contains("include/Test.hpp") ||
        watcher.pending().code || !watcher.pending().sources.empty()) return fail("Invalid source watch scope");
    watcher.toggle();
    for (const auto& [key, stamp] : *scanned) watcher.saved(root, root / key);
    if (watcher.pending().sources != sources || !watcher.pending().code) return fail("Missed editor save");
    watcher.pending() = {};
    for (auto key : {"import.settings.json", "imports/car/car.mtl", "animation-sources/rig.bin",
                     "assets/models/House.amesh"}) {
        std::error_code ec;
        std::filesystem::create_directories((root / key).parent_path(), ec);
        if (ec) return fail(ec.message());
        if (auto s = writeDocumentFile(root / key, "modified"); !s) return s;
        watcher.saved(root, root / key);
        if (!watcher.pending().code || !watcher.pending().requiresModuleBuild())
            return fail("Import change did not schedule a module build");
        watcher.pending() = {};
    }
    auto withImports = LiveReload::scan(root);
    if (!withImports || withImports->size() != scanned->size() + 4) return fail("Missing import watch");
    watcher.toggle();
    if (!watcher.pending().sources.empty() || watcher.pending().code || !watcher.pending().assets.empty())
        return fail("Disabled watcher retained pending writes");
    return reloadDependencies(root / "dependencies");
}
} // namespace
Status checkStudios(const std::filesystem::path& root, Surface& ui, Runtime& runtime) {
    if (StudioHost::command("Foo.anim.json") != "AnimationStudio" ||
        StudioHost::command("main.mixer.json") != "AudioStudio" ||
        StudioHost::command("Foo.shadergraph.json") != "ShaderStudio" ||
        StudioHost::command("Foo.ecs.json") != "BehaviorStudio" ||
        StudioHost::command("Slope.terrain.json") != "TerrainStudio" ||
        StudioHost::command("Room.world.json") != "WorldStudio" ||
        StudioHost::command("Foo.fx.json") != "EffectStudio" || !StudioHost::command("other.json").empty())
        return fail("Studio file routing mismatch");
    if (auto s = checkAnimation(root / "animation"); !s) return s;
    if (auto s = checkAnimationMenus(ui); !s) return s;
    if (auto s = checkAudioAssets(root / "audio"); !s) return s;
    if (auto s = checkDataStudio(root / "data",ui); !s) return s;
    if (auto s = checkShaderGraph(root / "shaders"); !s) return s;
    if (auto s = checkRecentProjects(); !s) return s;
    if (auto s = checkProjectLaunch(root / "project-selection"); !s) return s;
    if (auto s = Vcs::checkVersionControl(root / "version"); !s) return s;
    if (auto s = checkTerrainStudio(root / "terrain"); !s) return s;
    if (auto s = checkWorldEditor(root / "world"); !s) return s;
    if (auto s = effects(root); !s) return s;
    if (auto s = checkProjectFiles(root); !s) return s;
    if (auto s = behaviors(root,ui); !s) return s;
    if (auto s = checkStudioAccess(root / "studio-access", ui, runtime); !s) return s;
    if (auto s = checkBehaviorLogic(); !s) return s;
    if (auto s = checkBehaviorInteractions(ui); !s) return s;
    if (auto s = checkLivePanelSources(root); !s) return s;
    return reload(root / "reload");
}
} // namespace Editor
