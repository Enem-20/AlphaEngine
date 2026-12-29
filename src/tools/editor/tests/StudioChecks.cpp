#include "StudioChecks.hpp"
#include "AnimationChecks.hpp"
#include "AudioChecks.hpp"
#include "BehaviorStudio.hpp"
#include "BehaviorChecks.hpp"
#include "EffectStudio.hpp"
#include "LiveReload.hpp"
#include "ShaderGraphChecks.hpp"
#include "StudioHost.hpp"
#include "WorldChecks.hpp"
#include "TerrainChecks.hpp"
#include "VersionChecks.hpp"
#include "RecentProjectChecks.hpp"
#include "ProjectLaunchChecks.hpp"

namespace Editor {
namespace {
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

Status behaviors(const std::filesystem::path& root) {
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
    BehaviorStudio next;
    if (auto s = next.open(root, path, {&source, 1}); !s) return s;
    if (!next.save() || !writeDocumentFile(header, "manual") || next.save() ||
        readDocumentFile(header).value_or("") != "manual")
        return fail("Graph overwrote modified C++");
    return {};
}

Status reload() {
    LiveReload::Changes changes;
    LiveReload::Files files;
    files["src/components/X.cpp"].second = 7;
    files["assets/a.png"].second = 1;
    changes.observe(files);
    files["src/components/X.cpp"].second = 10;
    files["assets/a.png"].second = 2;
    changes.observe(files);
    if (changes.pending.code || !changes.pending.assets.empty()) return fail("Reloaded a partial write");
    files["assets/a.png"].second = 3;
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
    return {};
}
} // namespace
Status checkStudios(const std::filesystem::path& root) {
    if (StudioHost::command("Foo.anim.json") != "AnimationStudio" ||
        StudioHost::command("main.mixer.json") != "AudioStudio" ||
        StudioHost::command("Foo.shadergraph.json") != "ShaderStudio" ||
        StudioHost::command("Foo.ecs.json") != "BehaviorStudio" ||
        StudioHost::command("Slope.terrain.json") != "TerrainStudio" ||
        StudioHost::command("Room.world.json") != "WorldStudio" ||
        StudioHost::command("Foo.fx.json") != "EffectStudio" || !StudioHost::command("other.json").empty())
        return fail("Studio file routing mismatch");
    if (auto s = checkAnimation(root / "animation"); !s) return s;
    if (auto s = checkAudioAssets(root / "audio"); !s) return s;
    if (auto s = checkShaderGraph(root / "shaders"); !s) return s;
    if (auto s = checkRecentProjects(); !s) return s;
    if (auto s = checkProjectLaunch(root / "project-selection"); !s) return s;
    if (auto s = Vcs::checkVersionControl(root / "version"); !s) return s;
    if (auto s = checkTerrainStudio(root / "terrain"); !s) return s;
    if (auto s = checkWorldEditor(root / "world"); !s) return s;
    if (auto s = effects(root); !s) return s;
    if (auto s = behaviors(root); !s) return s;
    if (auto s = checkBehaviorLogic(); !s) return s;
    return reload();
}
} // namespace Editor
