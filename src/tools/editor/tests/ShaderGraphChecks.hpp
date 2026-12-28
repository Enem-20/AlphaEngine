#pragma once
#include "ShaderDocument.hpp"
#include "ShaderPreview.hpp"
#include "ShaderGpuPreview.hpp"
#include "ShaderExtensionChecks.hpp"

namespace Editor {
inline Alpha::Engine::Status checkShaderGraph(const std::filesystem::path& dir) {
    namespace fs = std::filesystem;
    using Alpha::Engine::fail;
    using Alpha::Engine::readDocumentFile;
    using Shaders::Document;
    using Shaders::Graph;
    using Shaders::Op;
    using Shaders::ShaderCompiler;
    auto graph = Graph::preset();
    const int base = graph.first(Op::Multiply)->id, pbr = graph.first(Op::PBR)->id;
    const int bloom = graph.first(Op::Bloom)->id;
    if (graph.link(pbr, base, 0) || graph.link(bloom, pbr, 0) || graph.link(bloom, bloom, 1) ||
        graph.get(base)->inputs[0] != graph.first(Op::Color)->id)
        return fail("Graph accepted a cycle or invalid domain");
    auto order = graph.order(graph.first(Op::Screen)->id);
    std::ranges::reverse(graph.nodes);
    if (!order || graph.order(graph.first(Op::Screen)->id) != order) return fail("Pass order depends on editor layout");
    auto encoded = Document::encode(graph, {});
    auto decoded = encoded ? Document::decode(*encoded) : Alpha::Engine::Result<Document>(fail("Encode failed"));
    if (!decoded || decoded->graph != graph || Document::decode(R"({"version":1,"nodes":[]})"))
        return fail("Graph serialization failed");
    auto files = ShaderCompiler::build(graph, "Metal");
    if (!files || !files->at("shaders/Metal.slang").contains("graphBRDF(") ||
        !files->at("graphics/Metal.json").contains("Bloom") || !files->at("materials/Metal.mat").contains("param"))
        return fail("Graph generation failed");
    auto json = Alpha::Json::Codec{}.parse(files->at("graphics/Metal.json"));
    auto* passes = json && json->find("passes") ? json->find("passes")->getIf<Alpha::Json::Array>() : nullptr;
    if (!passes || passes->size() != order->size() || *passes->back().find("target") != "screen")
        return fail("Render graph did not reach the screen");
    Shaders::Preview preview;
    if (!preview.update(graph, false, true)) return fail("Graph preview failed");
    auto pixels = preview.rgba;
    graph.get(pbr)->values[1] = 0;
    if (!preview.update(graph, false, true) || pixels == preview.rgba) return fail("Preview did not update PBR");
    pixels = preview.rgba;
    if (!preview.update(graph, false, false) || pixels == preview.rgba) return fail("Preview did not apply passes");
    auto shadow = Graph::shadows();
    auto sh = ShaderCompiler::build(shadow, "Wall");
    if (!sh || !sh->at("graphics/Wall.json").contains("graphShadow") ||
        !sh->at("shaders/Wall.slang").contains("graphShadow("))
        return fail("Missing depth receiver");
    {
        auto mapped = shadow;
        mapped.maps = {"textures/normal.png", "textures/metal.png", "textures/rough.png"};
        mapped.texture = "textures/base.png";
        mapped.get(mapped.first(Op::Color)->id)->op = Op::Texture;
        mapped.hdr = true;
        auto out = mapped.first(Op::Screen)->id;
        auto ao = mapped.add(Op::Occlusion, 350, 160, mapped.get(out)->inputs[0]);
        if (!mapped.link(ao, out, 0)) return fail("Cannot add occlusion pass");
        auto saved = Document::encode(mapped, {});
        if (!saved) return fail(saved.error());
        auto roundtrip = Document::decode(*saved);
        if (!roundtrip || roundtrip->graph != mapped) return fail("Lost graph maps or HDR");
        auto pack = ShaderCompiler::build(mapped,"Mapped");
        if (!pack) return fail(pack.error());
        const auto& src = pack->at("shaders/Mapped.slang");
        if (!src.contains("normalMap.Sample") || !src.contains("roughnessMap.Sample") ||
            !src.contains("metallicMap.Sample") || !src.contains("baseMap.Sample") ||
            !src.contains("sceneInput_graphShadow") || !src.contains("graphPack(") ||
            !pack->at("graphics/Mapped.json").contains("cameraDepth"))
            return fail("Missing graph map bindings, camera depth or HDR");
        auto mat = Shaders::PreviewProgram::build(mapped,true,true);
        if (!mat || mat->texture != mapped.texture || mat->parameters.back().rows.size() != 8 * Graph::limit ||
            mat->parameters.back().rows[0] != float(Op::Texture))
            return fail("GPU preview did not encode active nodes or textures");
        mapped.maps[0] = "../outside.png";
        if (Document::encode(mapped,{}) || ShaderCompiler::build(mapped,"Unsafe"))
            return fail("Graph allowed a map outside the project");
    }
    if (shadow.link(shadow.first(Op::Scene)->id, shadow.first(Op::Scene)->id, 0))
        return fail("Depth link accepted an image");
    shadow.remove(shadow.first(Op::Depth)->id);
    if (ShaderCompiler::build(shadow, "Wall")) return fail("Missing depth pass was silently accepted");
    shadow.connectShadowMap();
    if (!ShaderCompiler::build(shadow, "Wall")) return fail("Shadow map was not reconnected");
    graph.remove(base);
    if (ShaderCompiler::build(graph, "Broken") || !Document::encode(graph, {}))
        return fail("Incomplete graph is not draft-only");
    std::error_code ec;
    fs::create_directories(dir, ec);
    auto root = fs::canonical(dir, ec);
    if (ec) return fail("Cannot prepare Shader Graph checks");
    for (unsigned i = 0;; ++i) {
        auto work = root / ("graph-" + std::to_string(i));
        if (fs::create_directory(work, ec)) {
            root = work;
            break;
        }
        if (ec || i >= 100) return fail("Cannot create Shader Graph project");
    }
    StudioFiles tracked;
    Shaders::Storage storage(root, &tracked);
    Document doc;
    doc.graph = Graph::shadows();
    auto mat = root / "assets/materials/Wall.mat";
    auto file = root / "assets" / Document::file("Wall");
    fs::path draft = mat;
    tracked.modified = [&](const fs::path& path) { return path == draft; };
    if (storage.save(doc, "Wall") || fs::exists(file) || fs::exists(mat) || !tracked.changes.empty())
        return fail("Shader Graph wrote a batch with an open material draft");
    draft.clear();
    if (storage.save(doc, "../Outside") || !storage.save(doc, "Wall")) return fail("Shader Graph save failed");
    draft = file;
    if (!tracked.changes.contains(file) || !tracked.changes.contains(mat) || storage.open(file))
        return fail("Shader Graph ignored an open draft or missed written files");
    draft.clear();
    auto loaded = storage.open(file);
    if (!loaded || loaded->graph != doc.graph || storage.list() != std::vector<std::string>{"Wall"})
        return fail("Shader Graph reopen failed");
    auto profile = root / "assets/graphics.json";
    auto backup = root / "assets/graphics" / ("before-" + AssetFingerprint::hash("{}") + ".json");
    draft = profile;
    tracked.changes.clear();
    if (fs::exists(profile) || !Alpha::Engine::createDocumentFile(profile, "{}") || storage.activate(*loaded) ||
        fs::exists(backup) || !tracked.changes.empty() || readDocumentFile(profile).value_or("") != "{}")
        return fail("Render Graph ignored a graphics profile draft");
    draft.clear();
    if (!storage.activate(*loaded) || !tracked.changes.contains(profile) || !tracked.changes.contains(backup))
        return fail("Render Graph activation failed");
    if (readDocumentFile(backup).value_or("") != "{}" ||
        readDocumentFile(profile) != readDocumentFile(root / "assets/graphics/Wall.json"))
        return fail("Existing graphics profile not preserved");
    if (!Alpha::Engine::writeDocumentFile(mat, "edited externally")) return fail("Cannot prepare external edit");
    loaded->graph.origin[0] = 1;
    if (storage.save(*loaded, "Wall") || readDocumentFile(mat).value_or("") != "edited externally" ||
        readDocumentFile(file).value_or("") != doc.original)
        return fail("Graph overwrote an external edit");
    if (!storage.save(*loaded, "Second")) return fail("Graph Save As failed");
    fs::create_directory_symlink(root / "assets/shaders", root / "link", ec);
    if (!ec && storage.open(root / "link/Wall.shadergraph.json")) return fail("Graph followed a directory link");
    return checkShaderExtensions(storage,root);
}
}
