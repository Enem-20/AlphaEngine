#include "Check.hpp"
#include <Alpha/Engine/Drawable.hpp>
#include <Alpha/Engine/Material.hpp>
#include <Alpha/Engine/MeshRenderer.hpp>
#include <Alpha/Engine/Runtime.hpp>

using namespace Alpha::Engine;

static_assert(sizeof(TextureHandle) == sizeof(std::uint64_t));
static_assert(sizeof(Asset<Material>) == sizeof(AssetView));
static_assert(std::is_trivially_copyable_v<MeshHandle>);
static_assert(!std::is_convertible_v<MaterialHandle, TextureHandle>);
static_assert(!std::is_convertible_v<std::uint64_t, TextureHandle>);
static_assert(!std::is_convertible_v<MeshRef, TextureRef>);
static_assert(!TextureHandle{} && TextureHandle{1} < TextureHandle{2});
static_assert(TextureHandle{0x100000001ull}.value() == 0x100000001ull);
static_assert(std::same_as<decltype(Asset<Material>{}.handle()), MaterialHandle>);
static_assert(std::same_as<decltype(Asset<Texture>{}.handle()), TextureHandle>);
static_assert(std::same_as<decltype(Asset<Model>{}.handle()), MeshHandle>);

struct Water {
    static constexpr auto shader = "shaders/waves";
    static constexpr auto blend = "alpha";
    AssetRef<Texture> foam;
    float speed;
};

static void scene(std::string_view format) {
    const Config config{.workers = 2, .headless = true};
    auto writer = MUST(Runtime::create(config));
    auto* object = MUST(writer.createObject("marker"));
    MUST(object->addComponent(Material{
        .source = "effects/glow.mat", .texture = "override.png", .r = .75f, .g = .5f, .b = .25f, .a = .125f,
        .offsetU = -.25f, .offsetV = .5f, .scaleU = -2, .scaleV = 4, .blend = "opaque", .filter = "nearest",
        .shader = "shaders/ocean", .components = {"Water", "Wind"}}));
    auto* custom = object->getComponent<Material>();
    MUST(custom->setFloat("time", 0.75f));
    MUST(custom->setVec3("foamColor", 1, .5f, 0));
    MUST(custom->setTexture("foam", "water/foam.png"));
    MUST(custom->setDepth(Compare::LessEqual, false));
    custom->setStencil(Compare::Always, 4, StencilOp::Replace, StencilOp::Keep, StencilOp::Zero);
    custom->setCull(CullMode::Back, true);
    custom->setMasks(7, 15, 255);
    custom->variants.push_back({"shaders/patch", {"tessellation"}, {"Water"}, RasterState{.wireframe=true}});
    MUST(custom->setRow("offsets", 1, 1, 0));
    MUST(custom->setRow("offsets", 2, 0, 1));
    MUST(object->addComponent(Drawable{.space="screen", .shape="circle", .segments=24,
                                       .width=20, .height=16, .depth=2}));
    MUST(object->addComponent(RenderLayer{.name="markers", .visible=false}));
    auto* original = MUST(object->addComponent(GraphicsProfile{.source="profiles/night.json", .postProcessing=false, .priority=-3}));
    MUST(original->setEffectEnabled("fxaa", false));
    MUST(original->setEffectParams("grade", 1, 2, 3, -4));
    auto* statue = MUST(writer.createObject("statue"));
    MUST(statue->addComponent(Drawable{.model={"models/statue.obj"}}));
    const auto bytes = MUST(writer.serializeGame(format));
    auto reader = MUST(Runtime::create(config));
    MUST(reader.deserializeGame(bytes, format));
    auto* restored = reader.findObject(object->id());
    CHECK(restored);
    auto* data = restored->getComponent<Material>();
    CHECK(data && data->source == "effects/glow.mat" && data->texture == "override.png");
    CHECK(data->r == .75f && data->g == .5f && data->b == .25f && data->a == .125f);
    CHECK(data->offsetU == -.25f && data->offsetV == .5f && data->scaleU == -2 && data->scaleV == 4);
    CHECK(data->blend == "opaque" && data->filter == "nearest");
    CHECK(data->shader == "shaders/ocean" && data->components == std::vector<std::string>{"Water", "Wind"});
    CHECK(data->parameters == custom->parameters);
    CHECK(data->state == custom->state && data->variants == custom->variants);
    const auto* icon = restored->getComponent<Drawable>();
    CHECK(icon && icon->space == "screen" && icon->shape == "circle" && icon->segments == 24);
    CHECK(icon->width == 20 && icon->height == 16 && icon->depth == 2 && icon->model.path.empty());
    const auto* layer = restored->getComponent<RenderLayer>();
    CHECK(layer && layer->name == "markers" && !layer->visible);
    const auto* profile = restored->getComponent<GraphicsProfile>();
    CHECK(profile && profile->source == "profiles/night.json" && !profile->postProcessing && profile->priority == -3);
    CHECK(profile->overrides == original->overrides);
    auto* restoredStatue = reader.findObject(statue->id());
    CHECK(restoredStatue);
    const auto* model = restoredStatue->getComponent<Drawable>();
    CHECK(model && model->space == "world" && model->model.path == "models/statue.obj" && model->shape.empty());

#if ALPHA_HAS_STATIC_REFLECTION
    auto* lake = MUST(writer.createObject("lake"));
    const auto id = lake->id();
    MUST(lake->addComponent(Water{{"wave.png"}, 1.5f}));
    MUST(lake->addComponent(RenderLayer{.name="water"}));
    const auto waves = MUST(writer.serializeGame(format));
    CHECK(!waves.contains("shaders/waves"));
    MUST(writer.deserializeGame(waves, format));
    auto* loaded = writer.findObject(id);
    CHECK(loaded && !loaded->getComponent<Material>());
    const auto* water = loaded->getComponent<Water>();
    CHECK(water && water->foam.path == "wave.png" && water->speed == 1.5f);
    CHECK(loaded->getComponent<RenderLayer>()->name == "water");
#endif
}

int main(int argc, char** argv) {
    CHECK(argc == 3 || argc == 4);
    auto typedSurface = Material::textured(TextureRef{"wall.png"});
    CHECK(typedSurface.textureRef().path == "wall.png");
    CHECK(&typedSurface.textureRef().path == &typedSurface.texture);
    MUST(typedSurface.bindTexture("albedo", TextureRef{"override.png"}));
    MUST(typedSurface.bindTexture("normal", TextureRef{"normal.png"}));
    CHECK(typedSurface.textureRef().path == "override.png" && typedSurface.parameters.front().path == "normal.png");
    const std::string direct = "direct.png";
    MUST(typedSurface.bindTexture("albedo", AssetRefView<Texture>{direct}));
    CHECK(typedSurface.textureRef().path == direct);
    CHECK_ERROR(typedSurface.bindTexture("albedo", TextureRef{}));
    auto effect = Material::shaded(ShaderRef{"shaders/effect"});
    CHECK(effect.shaderRef().path == "shaders/effect");
    CHECK(!Asset<Texture>{}.handle());
    Texture unversioned{};
    unsigned released = 0;
    CHECK_ERROR(Asset<Texture>::take({Texture::assetType, sizeof(Texture), alignof(Texture), &unversioned, 0,
                                      &released, nullptr, [](void* p) noexcept { ++*static_cast<unsigned*>(p); }}));
    CHECK(released == 1);
    scene({});
#if ALPHA_DOCUMENT_FORMATS
    scene("json");
    scene("cbor");
#endif
    const std::filesystem::path root = "material-assets";
    const std::string file = "effects/glow.MAT";
    MUST(writeDocumentFile(root / file, R"({
        "texture": "sprites/star.png", "blend": "additive", "filter": "nearest",
        "shader": "shaders/spark", "components": ["Spark", "Light"],
        "r": 1, "g": 0.5, "b": 0, "a": 0.75,
        "offsetU": 0.25, "offsetV": -1, "scaleU": 2, "scaleV": -3
    })"));
    auto runtime = MUST(Runtime::create({.workers = 4, .assetRoot = root, .headless = true}));
    MUST(runtime.loadModule(argv[1]));
    auto resources = runtime.resources();
    CHECK_ERROR(resources.load<Material>(file));
    MUST(runtime.loadModule(argv[2]));
    CHECK_ERROR(resources.load<Texture>(file));
    auto material = MUST(resources.loadAsync<Material>(file).get());
    CHECK(material->source.empty() && material->texture == "sprites/star.png");
    CHECK(material->shader == "shaders/spark" && material->components.size() == 2);
    CHECK(!material->state && material->variants.empty());
    MUST(writeDocumentFile(root / "surface.mat", R"({
        "shader":"base.slang", "components":["Surface"], "blend":"premultiplied",
        "state":{"depth":"lessEqual", "depthWrite":true, "cull":"back", "clockwise":true,
                 "wireframe":true, "stencil":"always", "pass":"replace", "fail":"keep",
                 "depthFail":"zero", "reference":1, "readMask":255, "writeMask":17, "colorMask":7},
        "variants":[
            {"shader":"rich.slang", "requires":["geometry","vulkan"], "components":["Surface","Detail"],
             "state":{"depth":"off", "cull":"front", "pass":"incrementWrap", "depthWrite":false}},
            {"shader":"flat.slang", "requires":["opengl"]}
        ]
    })"));
    const auto surface = MUST(resources.load<Material>("surface.mat"));
    CHECK(surface->shader == "base.slang" && surface->blend == "premultiplied" && surface->variants.size() == 2);
    const RasterState state{.cull=CullMode::Back, .depth=Compare::LessEqual, .stencil=Compare::Always,
        .depthFail=StencilOp::Zero, .pass=StencilOp::Replace, .depthWrite=1, .reference=1,
        .writeMask=17, .colorMask=7, .clockwise=true, .wireframe=true};
    CHECK(surface->state == state);
    const auto& rich = surface->variants.front();
    CHECK(rich.shader == "rich.slang" && rich.features == std::vector<std::string>{"geometry", "vulkan"});
    CHECK(rich.components == std::vector<std::string>{"Surface", "Detail"});
    CHECK(rich.state && rich.state->cull == CullMode::Front && rich.state->pass == StencilOp::IncrementWrap);
    CHECK(rich.state->depth == Compare::Off && rich.state->depthWrite == 0 && !rich.state->wireframe);
    const auto& flat = surface->variants.back();
    CHECK(flat.shader == "flat.slang" && flat.components.empty() && !flat.state);
    MUST(writeDocumentFile(root / "ordered.mat", R"({
        "blend":"screen", "component":"Planet",
        "variants":[{"shader":"relief", "requires":["tessellation","compute","wireframe","stencil"]},
                    {"shader":"plain"}]
    })"));
    const auto ordered = MUST(resources.load<Material>("ordered.mat"));
    CHECK(ordered->shader.empty() && ordered->blend == "screen" && ordered->components[0] == "Planet");
    CHECK(ordered->variants.size() == 2 && ordered->variants.back().features.empty());
    MUST(writeDocumentFile(root / "mask.mat", R"({"blend":"multiply"})"));
    CHECK(MUST(resources.load<Material>("mask.mat"))->blend == "multiply");
    MUST(writeDocumentFile(root / "ranges.mat", R"({
        "blend":"screen", "filter":"nearest", "offsetV":-5, "scaleU":12, "a":0,
        "state":{"depth":"greaterEqual", "stencil":"notEqual", "pass":"decrementWrap",
                 "colorMask":15, "readMask":0, "writeMask":255, "clockwise":false}
    })"));
    const auto ranges = MUST(resources.load<Material>("ranges.mat"));
    CHECK(ranges->offsetV == -5 && ranges->scaleU == 12 && ranges->a == 0);
    CHECK(ranges->state && ranges->state->depth == Compare::GreaterEqual);
    CHECK(ranges->state->stencil == Compare::NotEqual && ranges->state->pass == StencilOp::DecrementWrap);
    CHECK(ranges->state->colorMask == 15 && ranges->state->readMask == 0 && ranges->state->writeMask == 255);
    MUST(writeDocumentFile(root / "single.mat", R"({"shader":"shaders/water","component":"Water"})"));
    CHECK(MUST(resources.load<Material>("single.mat"))->components == std::vector<std::string>{"Water"});
    CHECK(material->blend == "additive" && material->filter == "nearest");
    CHECK(material->r == 1 && material->g == .5f && material->b == 0 && material->a == .75f);
    CHECK(material->offsetU == .25f && material->offsetV == -1 && material->scaleU == 2 && material->scaleV == -3);
    MUST(runtime.jobs().parallelFor(48, [&](std::size_t) {
        CHECK(MUST(resources.load<Material>(file)).get() == material.get());
    }));
    auto watch = MUST(resources.watch<Material>(file));

    for (auto invalid : {"", "{", "[]", R"({"source":"other.mat"})", R"({"uv":0})",
                         R"({"component":"Light"})", R"({"shader":"../outside"})",
                         R"({"shader":"x","components":["A","A"]})", R"({"shader":"x","components":[]})",
                         R"({"shader":"x","component":"A","components":["B"]})",
                         R"({"shader":"x","components":[1]})", R"({"shader":"x","component":""})",
                         R"({"texture":false})", R"({"texture":"bad\u0000name"})",
                         R"({"texture":"../outside.png"})", R"({"texture":"C:\\x.png"})",
                         R"({"texture":"/abs.png"})", R"({"blend":"solid"})", R"({"filter":"bad"})",
                         R"({"blend":"Opaque"})", R"({"filter":""})", R"({"state":{"pass":"incrementwrap"}})",
                         R"({"state":null})", R"({"state":{"unknown":12}})", R"({"state":{"clockwise":1}})",
                         R"({"state":{"depth":"les"}})", R"({"state":{"stencil":false}})",
                         R"({"state":{"cull":"top"}})", R"({"state":{"pass":"incrementXX"}})",
                         R"({"state":{"colorMask":16}})", R"({"state":{"reference":256}})",
                         R"({"state":{"readMask":1.5}})", R"({"state":{"writeMask":-1}})",
                         R"({"variants":[]})", R"({"variants":false})", R"({"variants":[0]})",
                         R"({"variants":[{}]})", R"({"variants":[{"shader":"../unsafe"}]})",
                         R"({"variants":[{"shader":"x","requires":"vulkan"}]})",
                         R"({"variants":[{"shader":"x","requires":["unknown"]}]})",
                         R"({"variants":[{"shader":"x","requires":["opengl","vulkan"]}]})",
                         R"({"variants":[{"shader":"x","requires":["compute","compute"]}]})",
                         R"({"variants":[{"shader":"x","state":{"depthWrite":1}}]})",
                         R"({"variants":[{"shader":"x","components":["A","A"]}]})",
                         R"({"variants":[{"shader":"x","unknown":"option"}]})",
                         R"({"r":"1"})", R"({"g":-0.1})", R"({"b":1.00000001})",
                         R"({"a":2})", R"({"r":1,"r":0})", R"({"scaleV":1e40})", R"({"offsetU":true})",
                         R"({"offsetU":3e38,"scaleU":3e38})", R"({"offsetV":-3e38,"scaleV":-3e38})"}) {
        MUST(writeDocumentFile(root / "invalid.mat", invalid));
        MUST(runtime.invalidateResource("invalid.mat"));
        CHECK_ERROR(resources.load<Material>("invalid.mat"));
    }
    GameObject* reader{};
    if (argc == 4) {
        MUST(runtime.loadModule(argv[3]));
        MUST(writeDocumentFile(root / "material.lua", R"(
            local snapshot = assert(Resources.load("effects/glow.MAT"))
            local live = assert(Resources.watch("effects/glow.MAT"))
            local frame = 0
            function Update()
                frame = frame + 1
                assert(snapshot.type == "Material" and snapshot.texture == "sprites/star.png")
                assert(snapshot.shader == "shaders/spark" and snapshot.components[2] == "Light")
                snapshot.components[1] = "local"
                assert(snapshot.components[1] == "Spark")
                assert(snapshot.r == 1 and snapshot.g == 0.5 and snapshot.b == 0 and snapshot.a == 0.75)
                assert(snapshot.offsetU == 0.25 and snapshot.offsetV == -1)
                assert(snapshot.scaleU == 2 and snapshot.scaleV == -3)
                assert(snapshot.filter == "nearest" and snapshot.blend == "additive")
                assert(not pcall(function() snapshot.a = 0 end))
                if frame == 1 then
                    assert(live.version == snapshot.version and live.error == nil)
                elseif frame == 2 then
                    assert(live.error and live.version == snapshot.version and live.a == 0.75)
                else
                    assert(live.error == nil and live.version ~= snapshot.version)
                    assert(live.texture == "" and live.a == 1 and live.filter == "linear")
                    assert(live:reload().blend == "alpha")
                end
                self.setPosition(frame, 0, 0)
            end
        )"));
        reader = MUST(runtime.createObject("reader"));
        MUST(reader->addBehaviour("Lua", "material.lua"));
#if ALPHA_HAS_STATIC_REFLECTION
        MUST(reader->addComponent(Material{.source = file}));
        MUST(reader->addComponent(Water{{"sprites/foam.png"}, 2.f}));
        MUST(reader->addComponent(MeshRenderer{{"box.obj"}}));
        MUST(reader->addComponent(Camera3D{}));
        MUST(reader->addComponent(Drawable{.shape="sphere"}));
        MUST(reader->addComponent<VertexAttributes>());
        MUST(reader->addComponent(RenderLayer{}));
        MUST(reader->addComponent(GraphicsProfile{}));
        MUST(writeDocumentFile(root / "override.lua", R"(
            function Start()
                local water = assert(self.getComponent("Water"))
                assert(water.foam == "sprites/foam.png" and water.speed == 2)
                water.speed = 3.5
                water.foam = "sprites/wave.png"
                local geometry = assert(self.getComponent("MeshRenderer"))
                assert(geometry.model == "box.obj")
                geometry.model = "tree.fbx"
                self.getComponent("Camera3D").verticalFov = 45
                local draw = assert(self.getComponent("Drawable"))
                assert(draw.space == "world" and draw.shape == "sphere" and draw.segments == 32)
                local bad, reason = draw:addVertex(0, 0, 0, 0, 0)
                assert(bad == nil and type(reason) == "string")
                draw:clear()
                draw.model = "models/stone.obj"
                assert(self.getComponent("Alpha.Drawable.v1").model == "models/stone.obj")
                draw:clear()
                assert(draw:empty())
                draw.space, draw.width, draw.height, draw.depth = "screen", 40, 32, 2
                local a = assert(draw:addVertex(-1, 0, 0, 0, 0))
                local b = assert(draw:addVertex(1, 0, 0, 1, 0))
                local c = assert(draw:addVertex(0, 1, 0, 0.5, 1))
                assert(a == 0 and b == 1 and c == 2 and not draw:empty())
                local ok, err = draw:addTriangle(a, b, c + 1)
                assert(ok == nil and type(err) == "string")
                assert(draw:addTriangle(a, b, c))
                assert(draw:setNormal(c, 0, 2, 0))
                assert(draw:setVertex(c, 0.25, 1, 0, 0.75, 1))
                local attrs = assert(self.getComponent("VertexAttributes"))
                for i = 1, 3 do assert(attrs:append("current", i, -i)) end
                assert(not attrs:append("current", 1))
                local layer = assert(self.getComponent("RenderLayer"))
                assert(layer.name == "default" and layer.visible)
                layer.name, layer.visible = "hud", false
                local profile = assert(self.getComponent("GraphicsProfile"))
                assert(profile.source == "graphics.json" and profile.postProcessing and profile.priority == 0)
                profile.source, profile.postProcessing, profile.priority = "profiles/flat.json", false, 8
                assert(profile:allowsEffect("fxaa"))
                assert(profile:setEffectEnabled("fxaa", false))
                assert(not profile:allowsEffect("fxaa"))
                profile:resetEffect("fxaa")
                assert(profile:allowsEffect("fxaa"))
                assert(profile:setEffectParams("fxaa", 0.125, 0.03125, 8, 0.75))
                local m = assert(self.getComponent("Material"))
                assert(m.source == "effects/glow.MAT" and m.r == 1 and m.scaleV == 1)
                m.blend = "opaque"
                m.filter = "linear"
                m.texture = "override.png"
                m.shader = "shaders/receiver.slang"
                assert(m:setVec3("lightPosition", 1, 2, 3))
                assert(m:setFloat("softness", 0.25))
                assert(m:setFloat("softness", 0.5))
                assert(m:setTexture("normalMap", "textures/normals.png"))
                assert(m:setInt("count", -2))
                assert(m:setBool("active", true))
                assert(m:setVec4("mask", 1, 0, 0, 1))
                assert(m:setVec2("offset", 0.2, 0.6))
                m:resetParameter("offset")
                assert(m:setRow("basis", 1, 1, 0))
                assert(m:setRow("basis", 2, 0, 1))
                assert(not m:setRow("basis", 4, 0, 0))
                assert(m:setDepth(4, false))
                m:setCull(2, true)
                m:setStencil(8, 3, 2, 0, 0)
                assert(m:addVariant("rich.slang", "geometry"))
                assert(not m:setFloat("invalid field", 1))
                assert(not m:setFloat("albedo", 1))
                m.a = 0.25
                m.scaleV = -1
                assert(self.getComponent("Alpha.Material.v1").a == m.a)
            end
        )"));
        MUST(reader->addBehaviour("Lua", "override.lua"));
#endif
    }
    MUST(runtime.tick(0));
    if (reader) {
        CHECK(reader->transform().position.x == 1);
#if ALPHA_HAS_STATIC_REFLECTION
        const auto* data = reader->getComponent<Material>();
        const auto* water = reader->getComponent<Water>();
        CHECK(reader->getComponent<MeshRenderer>()->model.path == "tree.fbx");
        CHECK(reader->getComponent<Camera3D>()->verticalFov == 45);
        const auto* draw = reader->getComponent<Drawable>();
        CHECK(draw && draw->space == "screen" && draw->width == 40 && draw->height == 32 && draw->depth == 2);
        CHECK(draw->model.path.empty() && draw->shape.empty());
        CHECK(draw->indices == std::vector<std::uint32_t>{0, 1, 2} && draw->vertices.size() == 3);
        CHECK(draw->vertices[2].x == .25f && draw->vertices[2].u == .75f && draw->vertices[2].ny == 1);
        const auto* layer = reader->getComponent<RenderLayer>();
        CHECK(layer && layer->name == "hud" && !layer->visible);
        const auto* profile = reader->getComponent<GraphicsProfile>();
        CHECK(profile && profile->source == "profiles/flat.json" && !profile->postProcessing && profile->priority == 8);
        CHECK(profile->overrides.size() == 1 && profile->overrides[0].params->at(3) == .75f);
        CHECK(water->speed == 3.5f && water->foam.path == "sprites/wave.png");
        CHECK(data && data->texture == "override.png" && data->a == .25f && data->scaleV == -1);
        CHECK(data->shader == "shaders/receiver.slang" && data->parameters.size() == 7);
        CHECK(data->state && data->state->depth == Compare::LessEqual && !data->state->depthWrite);
        CHECK(data->state->cull == CullMode::Back && data->state->pass == StencilOp::Replace);
        CHECK(data->variants.size() == 1 && data->variants[0].features[0] == "geometry");
        CHECK(data->parameters.back().rows == std::vector<float>{1, 0, 0, 1});
        CHECK(reader->getComponent<VertexAttributes>()->channels.at(0).values ==
              std::vector<float>{1, -1, 2, -2, 3, -3});
        CHECK(data->parameters[0].numbers[2] == 3 && data->parameters[1].numbers[0] == .5f);
        CHECK(data->parameters[2].path == "textures/normals.png");
        CHECK(data->parameters[3].integer == -2 && data->parameters[4].integer == 1);
        CHECK(data->filter == "linear" && data->blend == "opaque" && material->a == .75f);
#endif
    }
    MUST(writeDocumentFile(root / file, R"({"blend":"invalid"})"));
    MUST(runtime.invalidateResource(file));
    MUST(runtime.tick(0));
    CHECK(watch.current().get() == material.get() && watch.current().handle() == material.handle() &&
          !watch.error().empty());
    MUST(writeDocumentFile(root / file, "{}"));
    MUST(runtime.invalidateResource(file));
    MUST(runtime.tick(0));
    auto defaults = watch.current();
    if (reader) CHECK(reader->transform().position.x == 3);
    CHECK(watch.error().empty() && defaults.handle() != material.handle());
    const auto selected = Material::from(MaterialRef{file});
    CHECK(MUST(selected.sourceRef().load(resources)).handle() == defaults.handle());
    CHECK(defaults->texture.empty() && defaults->filter == "linear" && defaults->blend == "alpha");
    CHECK(defaults->r == 1 && defaults->g == 1 && defaults->b == 1 && defaults->a == 1);
    CHECK(defaults->offsetU == 0 && defaults->offsetV == 0 && defaults->scaleU == 1 && defaults->scaleV == 1);
    MUST(runtime.loadModule(argv[2]));
    CHECK(MUST(MaterialRef{file}.load(resources)).handle() != defaults.handle());
    MUST(runtime.unloadModule("AlphaMaterial"));
    CHECK_ERROR(resources.load<Material>(file));
    CHECK(material->texture == "sprites/star.png" && defaults->blend == "alpha");
}
