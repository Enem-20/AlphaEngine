#pragma once
#include "StageEditors.hpp"
#include "ShaderSources.hpp"
#include "StageFieldChecks.hpp"
#include <set>

namespace Editor {
inline Status checkMaterialEditor(Runtime& runtime, Surface& ui) {
    if (auto status = checkStageFields(ui); !status) return status;
    ShaderSources sources;
    ShaderSources::Files files{{"a.slang", {}}, {"b.compute.slang", {}}, {"c.slangh", {}}, {"d.mat", {}}};
    std::set<std::string> changes;
    auto changed = [&](const std::string& path) { changes.insert(path); };
    sources.update(files, changed);
    sources.update(files, changed);
    if (!changes.empty() || sources.materials() != std::vector<std::string>{"a.slang"})
        return fail("Shader index reported unchanged files");
    files.erase("c.slangh");
    files.erase("d.mat");
    sources.update(files, changed);
    if (changes != std::set<std::string>{"a.slang", "b.compute.slang", "d.mat"})
        return fail("Missing dependent shaders after header deletion");
    changes.clear();
    files["a.slang"] += std::chrono::seconds(1);
    sources.update(files, changed);
    if (changes != std::set<std::string>{"a.slang"}) return fail("Unexpected shader rebuild");
    using Kind = MaterialParameter::Kind;
    using Field = ShaderReflection::Field;
    MaterialDraft draft;
    if (draft.load(R"({"texture":"assets/../secret"})") || draft.load(R"({"shader":"."})") ||
        draft.load(R"({"parameters":{"0bad":1}})") ||
        draft.load(R"({"variants":[{"shader":"a","requires":["opengl","vulkan"]}]})"))
        return fail("Invalid material contract accepted");
    const std::string original = R"({"filter":"nearest","parameters":{"switch":true,"tint":[1,2,3],"weights":[[1],[2]]}})";
    if (auto s = draft.load(original); !s) return s;
    if (draft.base.parameters.size() != 3 || draft.base.parameters.back().rows.size() != 2)
        return fail("Material parameter decoding failed");
    Field gain{"gain",Kind::Float,0}, tint{"tint",Kind::Vec3,0}, weights{"weights",Kind::Float,2};
    auto edited = draft.edit("gain","3",&gain);
    if (!edited || !draft.load(*edited) || draft.base.parameters.front().kind != Kind::Float ||
        draft.value("switch",true) != "true" || draft.value("filter",false) != "nearest")
        return fail("Material did not preserve typed parameters");
    if (draft.edit("tint","[1,2]",&tint) || draft.edit("weights","[[1]]",&weights) ||
        draft.edit("gain","true",&gain) || draft.edit("gain","nan",&gain) || draft.load(R"({"r":2})"))
        return fail("Invalid material value accepted");
    auto cleared = draft.edit("gain","",nullptr,true);
    if (!cleared || !draft.load(*cleared) || draft.base.parameters.size() != 3 ||
        ShaderReflection::decode("ASHA") || ShaderReflection::packet("test.slang") != "test.ashader")
        return fail("Material reset or packet validation failed");
    CodeDocument doc;
    doc.path = "assets/materials/preview.mat";
    doc.text = R"({"r":0.8})";
    AssetStages editors;
    editors.open(std::make_unique<MaterialEditor>());
    auto& stage = editors.get<MaterialEditor>()->stage;
    std::string saved;
    if (auto s = stage.open(doc,[&](auto& text) { saved = text; }); !s) return s;
    doc.text = R"({"r":0.25})";
    if (auto result = editors.reloadFiles(doc, [](const auto&) { return true; }); !result) return result;
    std::filesystem::path requested;
    auto openGraph=[&](const auto& path){requested=path;};
    for (bool modified : {true,false}) {
        ui.begin(nullptr);
        ui.mouse.inside=ui.mouse.pressed=true;
        ui.mouse.x=1295;
        ui.mouse.y=112;
        stage.inspector(ui,1050,300,modified,openGraph);
        if (modified ? !requested.empty() : requested!=doc.path) return fail("Unsafe material-to-graph transition");
    }
    ui.begin(nullptr);
    ui.gestures = {.wheelX = 1100, .wheelY = 170, .rows = 3};
    ui.mouse.inside = ui.mouse.pressed = true;
    ui.mouse.x = 1200;
    ui.mouse.y = 154 + 2 * 26 + 10;
    stage.inspector(ui,1050,300,false,openGraph);
    if (!stage.field.choosing()) return fail("Material fields moved while all rows fit");
    stage.field.cancel();
    PreviewTiles tiles;
    std::vector<std::string> shaders{"shaders/test.slang"};
    for (int i = 0; i < 3; ++i) {
        runtime.draw().begin();
        ui.begin(nullptr);
        ui.mouse.inside = ui.mouse.pressed = true;
        ui.mouse.x = 94;
        ui.mouse.y = 142;
        ui.region({64,58,220,460},0,0,220,460,[&] { stage.hierarchy(ui,220,460,shaders); });
        if (!stage.field.choosing()) return fail("Missing material shape selector");
        ui.mouse.y = 170 + i * 24;
        stage.field.choices(ui,nullptr);
        if (stage.field.active() || !saved.empty()) return fail("Material shape changed the document");
        ui.mouse = {};
        stage.inspector(ui,1050,300,false,openGraph);
        bool close = false;
        if (auto s = stage.draw(runtime,ui,{230,50,700,500},tiles,false,close,[]{}); !s) return s;
        const auto& frame = runtime.draw().frame();
        if (close || frame.count < 2 || frame.commands[0].points[0].x != 230 ||
            frame.commands[0].points[0].y != 82 || frame.commands[0].color != 0x202225)
            return fail("Expected preview background before material geometry");
        if (i == 2 && frame.count <= 2) return fail("Cube selection did not switch to 3D geometry");
        if (auto s = ui.finish(); !s) return s;
    }
    ui.begin(nullptr);
    ui.mouse.inside = ui.mouse.pressed = true;
    ui.mouse.x = 30;
    ui.mouse.y = 197;
    stage.hierarchy(ui,220,460,shaders);
    if (!draft.load(saved) || draft.base.shader != shaders.front() || !stage.change(doc.text))
        return fail("Material shader selection failed");
    if (draft.base.r != .25f) return fail("Material edit lost project replacement");
    doc.text = "{";
    if (editors.reloadFiles(doc, [](const auto&) { return true; }) || editors.active())
        return fail("Invalid project edit retained a stale material");
    ui.begin(nullptr);
    runtime.draw().begin();
    return {};
}
}
