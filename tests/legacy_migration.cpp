#include "Check.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Engine/RenderQuality.hpp>
#include <Alpha/Engine/Lighting3D.hpp>

using namespace Alpha::Engine;
namespace {
struct Legacy {
    static constexpr auto type = "Campaign.Health";
    unsigned hp{};
};
struct Health {
    static constexpr auto type = Legacy::type;
    unsigned current{}, maximum{};
    using Previous = Legacy;
    static Health upgrade(const Previous& old) noexcept { return {old.hp, 100}; }
};
struct Unrelated {
    static constexpr auto type = Legacy::type;
    bool flag{};
};

#if !ALPHA_PS1
// Reproduce the shipped v1 fields independently of the new reader.
struct OldQuality {
#if ALPHA_PACKED_GAME
    static constexpr auto type = "Alpha.RenderQuality.v1";
#else
    // Give the fixture writer its own ID to avoid registering v1 in the reader.
    static constexpr auto type = "Alpha.RenderQuality.v0";
#endif
    bool perPixel{true}, bloom{}, ssao{true}, toneMap{true}, occlusion{}, autoLod{true}, batchInstances{};
    unsigned shadowSize{256}, cascades{2};
    float exposure{2}, bloomThreshold{.7f}, bloomStrength{.8f}, aoStrength{.9f};
    float lodDistance{42};
    int priority{-3};
    material_storage::Path environment{"sky.png"};
};
struct OldSurface {
#if ALPHA_PACKED_GAME
    static constexpr auto type = "Alpha.Surface3D.v1";
#else
    static constexpr auto type = "Alpha.Surface3D.v0";
#endif
    float metallic{.25f}, roughness{.75f}, reflection{.5f}, emissive{2};
    bool castShadows{false}, receiveShadows{true};
    unsigned bakePX{1}, bakeNX{2}, bakePY{3}, bakeNY{4}, bakePZ{5}, bakeNZ{6};
    bool baked{true};
};
static_assert(sizeof(OldSurface) == sizeof(Surface3D));
#endif

#if ALPHA_PACKED_GAME
// Construct the original layout without registering two component pools
// under the same stable ID in this binary.
std::string historical(auto component, std::string_view) {
    using Old = decltype(component);
    constexpr auto format = fixed_detail::mix(fixed_detail::hash("Alpha.Scene.v1"), fixed_detail::Members<>::digest());
    unsigned char data[256]{};
    GameWriter out(data, sizeof(data), format);
    MUST(out.write(1u, 1u, true, true, Transform{}, 5u));
    MUST(out.writeBytes("Guard", 5));
    MUST(out.write(1u, fixed_detail::name<Old>(), fixedSchema<Old>(), 1u, 0u, component, 0u, 0u));
    return {reinterpret_cast<char*>(data), MUST(out.finish())};
}
#else
std::string historical(auto component, std::string_view format) {
    auto game = MUST(Runtime::create({.workers = 1, .headless = true}));
    auto* actor = MUST(game.createObject("Guard"));
    CHECK(actor->id() == 1);
    MUST(actor->addComponent(component));
    return MUST(game.serializeGame(format));
}
#endif

void check(char* executable, std::string_view format = {}) {
    auto old = historical(Legacy{72}, format);
    auto unknown = historical(Unrelated{true}, format);
#if !ALPHA_PS1
    auto quality = historical(OldQuality{}, format);
    auto surface = historical(OldSurface{}, format);
#if !ALPHA_PACKED_GAME
    const auto restoreId = [](std::string& archive, std::string_view fixture) {
        auto at = archive.find(fixture);
        CHECK(at != std::string::npos);
        do {
            archive[at + fixture.size() - 1] = '1';
            at = archive.find(fixture, at + fixture.size());
        } while (at != std::string::npos);
    };
    restoreId(quality, OldQuality::type);
    restoreId(surface, OldSurface::type);
#endif
#endif
    auto game = MUST(Runtime::create({.workers = 1, .headless = true}, executable));
    MUST(game.registerComponents<Health>());
    MUST(game.deserializeGame(old, format));
    auto* actor = game.findObject(1);
    CHECK(actor && actor->name() == "Guard");
    auto* hp = actor->getComponent<Health>();
    CHECK(hp && hp->current == 72 && hp->maximum == 100);
    hp->maximum = 125;
    auto current = MUST(game.serializeGame(format));
    CHECK(current != old);
    CHECK_ERROR(game.deserializeGame(unknown, format));
    CHECK_ERROR(game.deserializeGame(old.substr(0, old.size() - 1), format));
    CHECK(game.findObject(1) == actor && hp->maximum == 125);
    hp->current = 4;
    MUST(game.deserializeGame(current, format));
    hp = game.findObject(1)->getComponent<Health>();
    CHECK(hp && hp->current == 72 && hp->maximum == 125);
    CHECK(MUST(game.serializeGame(format)) == current);
#if !ALPHA_PS1
    MUST(game.registerComponents<RenderQuality>());
    MUST(game.deserializeGame(quality, format));
    auto* q = game.findObject(1)->getComponent<RenderQuality>();
    const RenderQuality expected{true, false, true, true, false, true, false,
                                 256, 2, 2, .7f, .8f, .9f, 42, -3, "sky.png"};
    CHECK(q && q->valid() && *q == expected);
    q->screenReflections = .5f;
    auto upgraded = MUST(game.serializeGame(format));
    MUST(game.deserializeGame(upgraded, format));
    CHECK(game.findObject(1)->getComponent<RenderQuality>()->screenReflections == .5f);
    MUST(game.registerComponents<Surface3D>());
    MUST(game.deserializeGame(surface, format));
    auto* material = game.findObject(1)->getComponent<Surface3D>();
    CHECK(material && material->alphaCutoff == 0 && material->metallic == .25f &&
          material->roughness == .75f && material->reflection == .5f && material->emissive == 2 &&
          !material->castShadows && material->receiveShadows && material->baked &&
          material->bakePX == 1 && material->bakeNX == 2 && material->bakePY == 3 &&
          material->bakeNY == 4 && material->bakePZ == 5 && material->bakeNZ == 6);
    material->alphaCutoff = 200;
    upgraded = MUST(game.serializeGame(format));
    MUST(game.deserializeGame(upgraded, format));
    CHECK(game.findObject(1)->getComponent<Surface3D>()->alphaCutoff == 200);
#endif
}
}

int main(int, char** argv) {
    check(argv[0]);
#if ALPHA_DOCUMENT_FORMATS && !ALPHA_PACKED_GAME
    check(argv[0], "json");
    check(argv[0], "cbor");
#endif
}
