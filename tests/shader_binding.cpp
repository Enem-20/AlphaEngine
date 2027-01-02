#include "Check.hpp"
#include "Fields.hpp"
#include "../src/modules/renderer/MaterialCatalog.hpp"
#include "../src/modules/renderer/Materials.hpp"
#include "opengl/ProgramCache.hpp"
#include <Alpha/Engine/GameObject.hpp>
#include <Alpha/Engine/SaveFile.hpp>
#include <bit>

using namespace Alpha::Engine;
using namespace Alpha::Engine::Render;

struct Mist {
    static constexpr auto shader = "cloud";
    std::string texture;
};
struct EmptyShader { static constexpr auto shader = ""; };
struct DynamicShader { inline static const char* shader = "changing"; };
static_assert(detail::MaterialClass<Lake> && detail::MaterialClass<Mist>);
static_assert(!detail::MaterialClass<Material> && !detail::MaterialClass<Water> &&
              !detail::MaterialClass<RenderLayer> && !detail::MaterialClass<DynamicShader>);

struct Fixture {
    Water water;
    Wind wind;
    std::vector<std::pair<const char*, ComponentView>> extra;
    Texture image{};
    Material one{.shader="fields", .components={"Water"}};
    Material two{.shader="fields", .components={"Water","Wind"}};
    std::string bytes = MUST(readDocumentFile("fields.ashader"));
    std::string catalog = "one.mat\ntwo.mat";
    unsigned reads{}, logs{}, version = 1;
    std::uint64_t streamVersion{};
    bool missing{};

    template<class T> static ComponentView view(const T& object) {
        static constexpr auto fields = detail::componentFields<T>();
        return {&object, fields.entries.data(), fields.used, &fields};
    }
    ComponentReader reader() {
        return {this, [](const void* p, const char* name) noexcept -> ComponentView {
            const auto& f = *static_cast<const Fixture*>(p);
            const std::string_view key(name);
            if (key == "Water") return view(f.water);
            if (!f.missing && (key == "Wind" || key == "Test.Wind.v1")) return view(f.wind);
            for (const auto& [type, value] : f.extra) if (key == type) return value;
            return {};
        }, 2 + extra.size(), [](const void* p, std::size_t i, const char** alias) noexcept {
            if (i >= 2) return static_cast<const Fixture*>(p)->extra[i - 2].first;
            *alias = i ? "Wind" : "Water";
            return i ? "Test.Wind.v1" : "Water";
        }};
    }
    Host services() {
        Host host{};
        host.context = this;
        host.log = [](void* p, const char*) noexcept { ++static_cast<Fixture*>(p)->logs; };
        host.readResource = [](void* p, const char* name, Receive receive, void* data) noexcept {
            auto& f = *static_cast<Fixture*>(p);
            const std::string_view path(name);
            if (path == "binding-stages.ashader") ++f.reads;
            else if (path != "alpha.materials" && path != "fields.ashader") return false;
            const auto& source = path == "alpha.materials" ? f.catalog : f.bytes;
            receive(data, source.data(), source.size(), f.version);
            return true;
        };
        host.loadAsset = [](void* p, const char* name, const char* type, AssetView* out,
                            char* error, std::size_t n) noexcept {
            auto& f = *static_cast<Fixture*>(p);
            const std::string_view path(name);
            if (path.ends_with(".mat")) {
                *out = {type, sizeof(Material), alignof(Material), path == "one.mat" ? &f.one : &f.two, f.version};
            } else if (path == "tile.bmp") {
                ++f.reads;
                *out = {type, sizeof(Texture), alignof(Texture), &f.image, f.version};
            } else {
                std::snprintf(error, n, "missing");
                return false;
            }
            return true;
        };
        return host;
    }
};

#if ALPHA_TEST_SLANG
static void pushConstants() {
    Fixture fixture;
    auto host = fixture.services();
    fixture.bytes = MUST(readDocumentFile("push_only.ashader"));
    auto direct = MUST(loadShader(host, "fields.slang", {}, true, {.words = 0}));
    CHECK(MUST(loadShader(host, "fields.avariant", direct, true, {.words = 0})) == direct);
    CHECK(!direct->hasMaterialSet() && direct->uniformWords == 0 && direct->wordCount == 4);
    CHECK_ERROR(loadShader(host, "fields.slang", {}, false, {.words = 3}));

    fixture.bytes = MUST(readDocumentFile("push_constants.ashader"));
    ++fixture.version;
    CHECK_ERROR(loadShader(host, "fields.slang", {}, true, {.words = 3}));
    CHECK_ERROR(loadShader(host, "fields.slang", {}, false, {.words = 11}));
    Material material;
    MUST(material.setFloat("opacity", .75f));
    MUST(material.setFloat("gain", .5f));
    MUST(material.setVec3("color", .25f, .5f, 1.f));
    for (bool vulkan : {false, true}) {
        auto program = MUST(loadShader(host, "fields.slang", {}, vulkan, {.words = vulkan ? 4u : 12u}));
        CHECK(program->hasMaterialSet() && program->uniformWords == 4 && program->wordCount == 12);
        ShaderPacket packet;
        MUST(packet.prepare(program, 1));
        ShaderPlan plan;
        std::vector<ComponentView> views;
        MUST(plan.capture(host, {}, {}, packet, views, nullptr, material.parameters));
        const auto& draw = packet.draws.front();
        CHECK(std::bit_cast<float>(draw.words[0]) == .75f);
        constexpr std::array<float, 8> push{.5f, 0, 0, 0, .25f, .5f, 1.f, 0};
        CHECK(std::ranges::equal(draw.pushConstants(), std::bit_cast<std::array<std::uint32_t, 8>>(push)));
    }
    const auto split = 24 + 3 * 24 + std::string_view("opacitygaincolor").size();
    CHECK(fixture.bytes[split] == 4);
    for (auto invalid : {1, 12, 16}) {
        fixture.bytes[split] = static_cast<char>(invalid);
        std::uint32_t checksum = 2166136261u;
        for (unsigned char c : std::string_view(fixture.bytes).substr(12)) checksum = (checksum ^ c) * 16777619u;
        for (unsigned i = 0; i < 4; ++i) fixture.bytes[8 + i] = static_cast<char>(checksum >> (8 * i));
        const auto result = loadShader(host, "fields.slang", {}, true);
        CHECK(!result && result.error().contains("Invalid fragment push constant range"));
    }
}

struct Bend {
    static constexpr auto type = "Test.Bend.v1";
    static constexpr auto shader = "fallback.slang";
    static constexpr auto stages = "binding-stages.slang";
    static constexpr RasterState state{.cull=CullMode::Back, .depth=Compare::LessEqual, .depthWrite=1};
    inline static const std::array variants{
        MaterialVariant{"unavailable.slang", {"vulkan", "tessellation"}},
        MaterialVariant{stages, {"vulkan", "geometry", "wireframe"}, {}, RasterState{.wireframe=true}},
        MaterialVariant{stages, {"vulkan", "geometry"}}
    };
    std::array<float, 3> weights{.25f, .5f, .75f};
    std::array<Vec3, 3> rotation{{{1, 2, 3}, {4, 5, 6}, {7, 8, 9}}};
    float intensity = .125f;
};

static void meshStages() {
    Fixture f;
    f.bytes = MUST(readDocumentFile("binding-stages.ashader"));
    Bend bend;
    f.extra = {{Bend::type, Fixture::view(bend)}};
    const auto reader = f.reader();
    const MaterialCatalog catalog;
    const auto* selected = MUST(catalog.match(reader));
    CHECK(selected && selected->state == Bend::state && std::ranges::equal(selected->variants, Bend::variants));
    auto host = f.services();
    host.assetEpoch = [](void* p) noexcept -> std::uint64_t { return static_cast<Fixture*>(p)->version; };
    host.nextResourceVersion = [](void* p) noexcept { return ++static_cast<Fixture*>(p)->streamVersion; };
    ShaderLimits limits{.geometry=true, .wireframe=true};
    CHECK_ERROR(loadShader(host, Bend::stages, {}, true));
    CHECK_ERROR(loadShader(host, Bend::stages, {}, false, limits));
    f.reads = 0;

    const std::array<ModelVertex, 3> vertices{};
    const std::array indices{0u, 1u, 2u};
    const Model model{vertices, indices};
    const auto asset = MUST(Asset<Model>::take({Model::assetType, sizeof(Model), alignof(Model), &model, 1}));
    VertexAttributes attributes;
    for (float i : {1.f, 2.f, 3.f}) {
        MUST(attributes.append("weight", i * .25f));
        MUST(attributes.append("offset", i, i + 1, i + 2));
    }
    CHECK_ERROR(attributes.append("offset", 1));
    Materials materials(1);
    Snapshot pending(1), frame(1);
    auto draw = [&](Snapshot& target, const Material& material) {
        target.discard();
        target.models.push_back(asset);
        auto& mesh = target.meshes.emplace_back(MeshDraw{&target.models.front()});
        auto& quad = target.shards.front().quads.emplace_back(Quad{0, 42, {}, {1, 1, 1, 1}});
        quad.mesh = &mesh;
        MUST(materials.apply(0, 0, quad, material, reader, &attributes));
        return materials.resolve(host, target, true, limits);
    };
    MUST(draw(pending, *selected));
    const auto& first = pending.collect().front();
    CHECK(first.state == Bend::variants[1].state && first.shader && first.mesh && first.mesh->stream);
    const auto& program = *first.shader->program;
    CHECK(!program.vertex.spirv.empty() && !program.geometry.spirv.empty());
    CHECK(program.attributes == std::vector<ShaderAttribute>{{"offset", 3, 3}, {"weight", 4, 1}});
    constexpr std::array<float, 28> expected{.125f, 0, 0, 0, 1, 2, 3, 0, 4, 5, 6, 0, 7, 8, 9, 0,
                                            .25f, 0, 0, 0, .5f, 0, 0, 0, .75f, 0, 0, 0};
    constexpr auto words = std::bit_cast<std::array<std::uint32_t, 28>>(expected);
    CHECK(std::ranges::equal(first.shader->words, words));
    const auto* original = first.mesh->stream;
    const std::vector<float> packed{1, 2, 3, .25f, 2, 3, 4, .5f, 3, 4, 5, .75f};
    CHECK(original->stride == 4 && original->data == packed && original->version == 1);

    bend.rotation[1].z = 24;
    MUST(draw(frame, *selected));
    const auto& second = frame.collect().front();
    CHECK(second.mesh->stream == original && f.reads == 1 && f.streamVersion == 1);
    CHECK(std::bit_cast<float>(second.shader->words[10]) == 24);
    attributes.channels.front().values[1] = .875f;
    MUST(draw(frame, *selected));
    const auto* changed = frame.collect().front().mesh->stream;
    CHECK(changed && changed != original && changed->version == 2 && changed->data[7] == .875f);
    CHECK(f.reads == 1 && original->data == packed && std::ranges::equal(first.shader->words, words));

    limits.wireframe = false;
    MUST(draw(frame, *selected));
    const auto& fallback = frame.collect().front();
    CHECK(fallback.state == Bend::state && fallback.mesh->stream == changed && f.logs == 0);
    Material scripted{.shader=Bend::stages};
    MUST(scripted.setFloat("intensity", expected[0]));
    for (unsigned i = 0; i < 3; ++i) {
        const auto offset = 4 + 4 * i;
        MUST(scripted.setRow("rotation", i + 1, expected[offset], expected[offset + 1], expected[offset + 2]));
        if (i < 2) MUST(scripted.setRow("weights", i + 1, expected[16 + 4 * i]));
    }
    CHECK_ERROR(draw(frame, scripted));
    MUST(scripted.setRow("weights", 3, .75f));
    MUST(draw(frame, scripted));
    CHECK(std::ranges::equal(frame.collect().front().shader->words, words));
    MUST(attributes.append("weight", 1));
    CHECK_ERROR(draw(frame, scripted));
    CHECK(first.mesh->stream == original && original->data == packed);
}
#endif

static void programVersions() {
    struct Program { unsigned id{}; };
    GL::ProgramCache<Program> first, second;
    ShaderProgram shader;
    shader.path = "water";
    shader.version = 1;
    shader.wordCount = 1;
    shader.fields.push_back({"level", ShaderKind::Float, 0});
    unsigned builds{}, logs{};
    auto build = [&](const ShaderProgram& source) -> Result<Program> {
        ++builds;
        if (source.version != 1) return fail("Rejected");
        return Program{builds};
    };
    auto log = [&](const char* message) {
        CHECK(std::string_view(message) == "water: Rejected");
        ++logs;
    };
    std::vector<unsigned> deleted;
    auto release = [&](unsigned id) { deleted.push_back(id); };
    auto* original = MUST(first.resolve(shader, build, log));
    CHECK(original->id == 1 && MUST(second.resolve(shader, build, log))->id == 2);
    first.collect(release);
    shader.version = 2;
    CHECK(MUST(first.resolve(shader, build, log)) == original);
    first.collect(release);
    shader.wordCount = 2;
    CHECK_ERROR(first.resolve(shader, build, log));
    first.collect(release);
    shader.wordCount = 1;
    CHECK(deleted.empty() && MUST(first.resolve(shader, build, log)) == original);
    CHECK(builds == 3 && logs == 1);
    first.collect(release);
    shader.version = 3;
    shader.fields.front().kind = ShaderKind::Int;
    CHECK_ERROR(first.resolve(shader, build, log));
    first.collect(release);
    CHECK(deleted == std::vector<unsigned>{1});
    first.clear(release);
    second.clear(release);
    CHECK(deleted == std::vector<unsigned>{1, 2});
}

int main() {
    programVersions();
    Fixture fixture;
    auto host = fixture.services();
    MaterialCatalog catalog;
    catalog.refresh(host);
    auto reader = fixture.reader();
    CHECK(MUST(catalog.match(reader))->source == "two.mat");
    fixture.missing = true;
    CHECK(MUST(catalog.match(reader))->source == "one.mat");
    fixture.missing = false;
    fixture.catalog += "\nother.mat";
    ++fixture.version;
    catalog.refresh(host);
    CHECK_ERROR(catalog.match(reader));

    auto program = MUST(loadShader(host, "fields.shade", {}, false));
    CHECK(program->fields.size() == 7 && program->samplerCount == 1);
    CHECK(MUST(loadShader(host, "fields", program, false)) == program);
    auto original = fixture.bytes;
    fixture.bytes.back() ^= 1;
    ++fixture.version;
    CHECK_ERROR(loadShader(host, "fields", program, false));
    fixture.bytes = original;
    ++fixture.version;

    Materials materials(2);
    Snapshot frame(2), pending(2);
    auto draw = [&](const Material& m, ShaderLimits limits = {}) {
        frame.discard();
        for (unsigned i = 0; i < 2; ++i) {
            auto& quad = frame.shards[i].quads.emplace_back(Quad{0, i, {}, {1, 1, 1, 1}});
            MUST(materials.apply(i, 0, quad, m, reader));
        }
        return materials.resolve(host, frame, false, limits);
    };
    const Material selected{.source="two.mat"};
    MUST(draw(selected));
    auto batch = frame.collect();
    const auto* data = batch[0].shader;
    CHECK(data && data->textures[0]->get() == &fixture.image && fixture.reads == 1);
    CHECK(batch[1].shader->textures[0] == data->textures[0]);
    std::array<float, 12> expected{1, 2, 3, .125f, .5f, .25f, 0, 0, 1, .5f, .25f, 1};
    auto words = std::bit_cast<std::array<std::uint32_t, 12>>(expected);
    words[6] = std::uint32_t(-2);
    words[7] = 1;
    CHECK(std::ranges::equal(data->words, words));
    std::swap(frame, pending);
    const auto oldVersion = data->program->version;
    fixture.water.strength = .75;
    fixture.bytes = "invalid";
    ++fixture.version;
    MUST(draw(selected));
    auto* updated = frame.collect()[0].shader;
    CHECK(updated->program->version == oldVersion && fixture.logs == 1);
    CHECK(std::bit_cast<float>(updated->words[3]) == .75f && std::ranges::equal(data->words, words));
    MUST(draw(selected));
    CHECK(fixture.logs == 1);
    fixture.bytes = original;
    ++fixture.version;
    MUST(draw(selected));
    CHECK(frame.collect()[0].shader->program->version != oldVersion);
    CHECK(std::ranges::equal(data->words, words) && data->program->version == oldVersion);
    std::weak_ptr<ShaderPacket> reusable = frame.shaders.front();
    MUST(draw(selected));
    CHECK(!reusable.expired() && reusable.lock() != frame.shaders.front());
    MUST(draw(selected));
    CHECK(reusable.lock() == frame.shaders.front());
    const auto retained = frame.shaders.front();
    const auto saved = retained->words;
    fixture.water.strength = .5;
    MUST(draw(selected));
    MUST(draw(selected));
    CHECK(retained != frame.shaders.front() && retained->words == saved);
    CHECK(std::bit_cast<float>(frame.collect()[0].shader->words[3]) == .5f);
    fixture.water.strength = .75;

    fixture.bytes = MUST(readDocumentFile("large.ashader"));
    ++fixture.version;
    CHECK_ERROR(loadShader(host, "fields", {}, false, {19, 5}));
    CHECK_ERROR(loadShader(host, "fields", {}, false, {20, 4}));
    MUST(draw(selected, {12, 3}));
    CHECK(!frame.collect()[0].shader->program->extended);
    MUST(draw(selected, {20, 5}));
    const auto expanded = frame.collect();
    const auto* wide = expanded[0].shader;
    CHECK(wide->program->extended && wide->words.size() == 20 && wide->textures.size() == 5);
    CHECK(expanded[1].shader->words.data() == wide->words.data() + 20);
    CHECK(std::bit_cast<float>(wide->words[18]) == .6f);
    CHECK(wide->textures[4]->get() == &fixture.image);
    CHECK(data->words.size() == 12 && data->textures.size() == 1);

    fixture.missing = true;
    CHECK_ERROR(draw(selected));
    fixture.missing = false;
    CHECK_ERROR(draw(fixture.one));
    auto duplicate = fixture.two;
    duplicate.components.push_back("Test.Wind.v1");
    CHECK_ERROR(draw(duplicate));
    fixture.water.foam.path = "missing.bmp";
    CHECK_ERROR(draw(fixture.two));
    fixture.water.foam.path = "tile.bmp";
    MUST(draw(fixture.two));

    Lake lake;
    Mist mist;
    EmptyShader invalid;
    MaterialCatalog empty;
    CHECK(!MUST(empty.match(reader)));
    fixture.extra = {{Lake::type, Fixture::view(lake)}};
    reader = fixture.reader();
    const auto* chosen = MUST(empty.match(reader));
    CHECK(chosen && chosen == MUST(catalog.match(reader)));
    CHECK(chosen->source.empty() && chosen->shader == "fields.slang" && chosen->texture == "tile.bmp");
    CHECK(chosen->components == std::vector<std::string>{Lake::type});
    fixture.bytes = original;
    ++fixture.version;
    MUST(draw(*chosen));
    const auto& tile = frame.collect()[0];
    CHECK(tile.blend == MaterialBlend::Additive && tile.filter == MaterialFilter::Nearest);
    CHECK(tile.texture && tile.texture->get() == &fixture.image);
    CHECK(tile.shader && std::bit_cast<float>(tile.shader->words[3]) == .625f);
    lake.strength = .375f;
    MUST(draw(*chosen));
    CHECK(std::bit_cast<float>(frame.collect()[0].shader->words[3]) == .375f);
    fixture.extra.emplace_back("Mist", Fixture::view(mist));
    CHECK_ERROR(empty.match(fixture.reader()));
    fixture.extra.erase(fixture.extra.begin());
    const auto* defaults = MUST(empty.match(fixture.reader()));
    CHECK(defaults && defaults->shader == "cloud" && defaults->components == std::vector<std::string>{"Mist"});
    CHECK(defaults->blend.empty() && defaults->texture.empty());
    fixture.extra = {{"EmptyShader", Fixture::view(invalid)}};
    CHECK_ERROR(empty.match(fixture.reader()));
    fixture.extra = {{Lake::type, Fixture::view(lake)}};
#if ALPHA_TEST_SLANG
    pushConstants();
    meshStages();
    fixture.bytes = MUST(readDocumentFile("layered.ashader"));
    ++fixture.version;
    auto slang = MUST(loadShader(host, "fields.slang", {}, true));
    CHECK(slang->extended && slang->spirv[1] == 0x10000 && slang->profiles[0].starts_with("#version 120"));
    CHECK(slang->profiles[1].starts_with("#version 130") && slang->profiles[2].starts_with("#version 150"));
    CHECK(slang->profiles[3].starts_with("#version 330") && slang->fields.size() == 8);
    {
        Fixture legacy;
        legacy.bytes = fixture.bytes;
        for (unsigned i = 1; i < 4; ++i) {
            constexpr std::string_view flat = "flat in vec4 alphaTint;";
            const auto pos = legacy.bytes.find(flat);
            CHECK(pos != std::string::npos);
            legacy.bytes.replace(pos, flat.size(), "in vec4 alphaTint;     ");
        }
        std::uint32_t checksum = 2166136261u;
        for (unsigned char c : std::string_view(legacy.bytes).substr(12)) checksum = (checksum ^ c) * 16777619u;
        for (unsigned i = 0; i < 4; ++i) legacy.bytes[8 + i] = static_cast<char>(checksum >> (8 * i));
        auto restored = MUST(loadShader(legacy.services(), "fields.slang", {}, false));
        CHECK(restored->profiles[0] == slang->profiles[0] && restored->spirv == slang->spirv);
        for (unsigned i = 1; i < 4; ++i)
            CHECK(restored->profiles[i].contains("\nflat in vec4 alphaTint;"));
    }
    CHECK_ERROR(loadShader(host, "fields", {}, true, {19, 2}));
    CHECK_ERROR(loadShader(host, "fields", {}, true, {20, 1}));
    MUST(draw(fixture.two, {20, 2}));
    const auto* layered = frame.collect()[0].shader;
    CHECK(layered->textures.size() == 2 && layered->words.size() == 20);
    CHECK(layered->words[0] == std::uint32_t(-2) && layered->words[1] == 0);
    CHECK(std::bit_cast<float>(layered->words[4]) == 1.f && std::bit_cast<float>(layered->words[7]) == .75f);
    CHECK(layered->words[8] == 1 && std::bit_cast<float>(layered->words[12]) == .5f);
    CHECK(std::bit_cast<float>(layered->words[18]) == .25f);
    MUST(draw(*chosen, {20, 2}));
    const auto* automatic = frame.collect()[0].shader;
    CHECK(automatic->textures.size() == 2 && automatic->words[0] == std::uint32_t(-7));
    CHECK(std::bit_cast<float>(automatic->words[7]) == .375f);
    Material scripted{.shader="fields.slang"};
    MUST(scripted.setVec3("colorGain", 1, 2, 3));
    MUST(scripted.setFloat("strength", .625f));
    MUST(scripted.setBool("shine", true));
    MUST(scripted.setInt("layer", -4));
    MUST(scripted.setVec2("drift", .125f, .25f));
    MUST(scripted.setVec4("maskColor", 0, 0, 0, 1));
    MUST(scripted.setTexture("foam", "tile.bmp"));
    MUST(scripted.setTexture("mapA", "tile.bmp"));
    MUST(draw(scripted));
    const auto* dynamic = frame.collect()[0].shader;
    CHECK(dynamic->words[0] == std::uint32_t(-4) && dynamic->words[8] == 1);
    CHECK(std::bit_cast<float>(dynamic->words[7]) == .625f && std::bit_cast<float>(dynamic->words[12]) == .125f);
    CHECK(dynamic->textures.size() == 2 && dynamic->textures[0] == dynamic->textures[1]);
    MUST(scripted.setBool("strength", true));
    CHECK_ERROR(draw(scripted));
    scripted.resetParameter("strength");
    CHECK_ERROR(draw(scripted));
    MUST(scripted.setFloat("strength", .125f));
    MUST(scripted.setFloat("typo", 1));
    CHECK_ERROR(draw(scripted));
    scripted.resetParameter("typo");
    MUST(draw(scripted));
    scripted.clearParameters();
    CHECK_ERROR(draw(scripted));
#endif
    fixture.water.strength = std::numeric_limits<double>::infinity();
    CHECK_ERROR(draw(fixture.two));
}
