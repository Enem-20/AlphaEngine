#include "Check.hpp"
#include <Alpha/Engine/detail/SceneObjects.hpp>
#include <Alpha/Engine/FixedMesh.hpp>
#include <Alpha/Engine/detail/RectangleCache.hpp>
#include <Alpha/Engine/GameFrame.hpp>
#include <Alpha/Engine/FixedFont.hpp>
#include <Alpha/Engine/FixedAtlas.hpp>
#include <array>
#include <cmath>
#include <numbers>
#include <limits>

using namespace Alpha::Engine;

bool Alpha::Engine::detail::projectMesh(const MeshProjection&, const ModelVertex* vertices,
                                       unsigned count, ProjectedVertex* out) {
    for (unsigned i = 0; i < count; ++i)
        out[i] = {short(vertices[i].x), short(vertices[i].y), unsigned(vertices[i].z)};
    return true;
}

namespace {
struct Move {
    void Update(FixedScriptContext& ctx, float) { ctx.transform().position.x += 1; }
};
struct Spin {
    void Update(FixedScriptContext& ctx, float) { ctx.transform().rotation.z += 90; }
};

void checkFontMask() {
    UI::FixedFont font;
    std::array<unsigned char, 210 * 28> glyphs{};
    for (unsigned i = 0; i < 210; ++i) {
        glyphs[i * 28] = i + 1;
        for (unsigned y = 0; y < 12; ++y) {
            const unsigned bits = 1u << ((i + y) % 12);
            glyphs[i * 28 + 4 + y * 2] = bits & 255;
            glyphs[i * 28 + 5 + y * 2] = (bits >> 8) | 0xf0;
        }
    }
    CHECK(font.load(glyphs));
    auto texture = font.texture();
    CHECK(texture.valid() && texture.mask);
    glyphs[4] = 0;
    glyphs[209 * 28] = 209;
    CHECK(!font.load(glyphs));
    CHECK(font.texture().revision == texture.revision);
    CHECK(font.texture().mask[0] == 1);
    FixedAtlas<1> atlas;
    CHECK(atlas.insert(texture));
    auto page = atlas.page(0);
    FixedAtlas<1> next;
    CHECK(next.insert(texture));
    CHECK(next.page(0).valid() && next.page(0).pixels == page.pixels);
    const std::uint16_t pixel = 0xffff;
    auto patch = next.insert({&pixel, 1, 1, 1});
    CHECK(patch && next.page(0).pixels != page.pixels);
    const unsigned offset = patch->area.v * page.width + patch->area.u;
    CHECK(!page.pixels[offset] && next.page(0).pixels[offset] == pixel);
    for (unsigned y = 0; y < texture.height; ++y)
        for (unsigned x = 0; x < texture.width; ++x) {
            const unsigned glyph = y / 12 * 21 + x / 12;
            CHECK(page.pixels[y * page.width + x] == (x % 12 == (glyph + y) % 12 ? 0xffff : 0));
        }
    texture.pixels = page.pixels;
    CHECK(!texture.valid());
    glyphs.fill(0);
    CHECK(font.load({glyphs.data(), 28}));
    std::uint16_t row[252];
    font.texture().expandMaskRow(119, row);
    for (auto pixel : row) CHECK(!pixel);
}

void checkReplay() {
    GameFrame frame;
    frame.begin();
    DrawCommand commands[2]{};
    commands[0].color = 0xff1100;
    commands[1].surface.page = 2;
    commands[1].mapping.mapped = true;
    commands[1].points[3] = {-200, 300};
    commands[1].mapping.corners[2] = {5, 219};
    commands[1].surface.blend = 1;
    CHECK(frame.replay({}));
    CHECK(frame.replay(commands));
    auto view = frame.frame();
    CHECK(view.count == 2 && view.commands[0].color == commands[0].color);
    CHECK(view.commands[1].surface.page == 2 && view.commands[1].mapping.mapped);
    CHECK(view.commands[1].points[3].x == -200 && view.commands[1].points[3].y == 300);
    CHECK(view.commands[1].mapping.corners[2].v == 219 && view.commands[1].surface.blend == 1);
    while (frame.frame().count + 1 < GameLimits::drawCommands) CHECK(frame.submit(commands[0]));
    CHECK(!frame.replay(commands));
    CHECK(frame.frame().count == GameLimits::drawCommands - 1);
    CHECK(frame.replay({commands, 1}));
    CHECK(frame.frame().count == GameLimits::drawCommands);
}

void checkProjectedMesh() {
    FixedMeshRenderer<4, 4> renderer;
    ModelVertex vertices[]{{20,20,8192}, {40,20,16384}, {20,40,24576}, {40,40,32767}};
    vertices[1].u = vertices[2].v = vertices[3].u = vertices[3].v = 1;
    constexpr unsigned indices[]{0,1,2, 1,3,2};
    MUST(renderer.begin(320, 240));
    renderer.setSurface({}, {.u=8, .v=4, .w=16, .h=32}, 0xffffff);
    MUST(renderer.draw({}, vertices, indices));
    vertices[1].u = .5f;
    MUST(renderer.draw({}, vertices, indices));
    DrawCommand commands[4];
    FrameEncoder output(commands, 4);
    MUST(renderer.submit(output));
    CHECK(output.frame().count == 4 && renderer.acceleratedVertices() == 8);
    CHECK(commands[0].mapping.mapped && commands[0].points[0].x == 40);
    CHECK(commands[0].mapping.corners[0].u == 24 && commands[0].mapping.corners[2].v == 36);
    CHECK(commands[1].mapping.corners[0].u == 16);
    CHECK(commands[2].points[0].x == 20 && commands[2].mapping.corners[1].u == 24);
    CHECK(commands[3].mapping.corners[1].u == 16);
    vertices[2].v = std::numeric_limits<float>::quiet_NaN();
    CHECK_ERROR(renderer.draw({}, vertices, indices));
}

void checkDepthOrder() {
    struct Vertex { float x, y, z; };
    constexpr Vertex vertices[]{{-.1f,-.1f,0}, {.1f,-.1f,0}, {0,.1f,0}};
    constexpr unsigned indices[]{0,1,2};
    constexpr unsigned count = 257;
    DrawCommand commands[count];
    FrameEncoder output(commands, count);
    FixedMeshRenderer<3, count> renderer;
    auto depth = [](unsigned i) { return (i * 13) % 29; };
    for (unsigned size : {count, 31u, 32u, 1u}) {
        output.begin();
        MUST(renderer.begin(320, 240));
        for (unsigned i = 0; i < size; ++i) {
            Transform t{};
            t.position.z = 4.f - float(depth(i)) * .25f;
            MUST(renderer.draw(t, vertices, indices, i));
        }
        FrameEncoder small(commands, size - 1);
        CHECK_ERROR(renderer.submit(small));
        CHECK(small.frame().count == 0);
        MUST(renderer.submit(output));
        CHECK(output.frame().count == size);
        unsigned pos = 0;
        for (unsigned z = 29; z--;)
            for (unsigned i = 0; i < size; ++i)
                if (depth(i) == z) CHECK(commands[pos++].color == i);
    }
}

void checkAnimation() {
    using namespace FixedMath;
    static_assert(fromFloat<8>(-1.5f) == -384 && toFloat<8>(-384) == -1.5f);
    static_assert(sin12(1024) == 4096 && cos12(2048) == -4096 && sin12(4096) == 0);
    for (unsigned phase = 0; phase < 4096; ++phase) {
        const double radians = phase * (2 * std::numbers::pi / 4096);
        CHECK(sin12(phase) == std::lround(4096 * std::sin(radians)));
        CHECK(cos12(phase) == std::lround(4096 * std::cos(radians)));
    }
    for (unsigned bit = 0; bit < 31; ++bit) {
        const int power = 1 << bit;
        for (int value : {power - 1, power, power + 1}) {
            const int shift = std::max(0, std::bit_width(unsigned(value)) - 24);
            const float expected = float((value >> shift) << shift) / 256;
            CHECK(toFloat<8>(value) == expected);
            CHECK(toFloat<8>(-value) == -expected);
        }
    }
    CHECK(toFloat<8>(-2147483647 - 1) == -8388608.f);
    for (float angle : {0.f, 1.f, 90.f, 180.f, 360.f, 2048.5f, 3065399.75f, 1e7f}) {
        const auto expected = unsigned((static_cast<long long>(angle * 512.) + 22) / 45);
        CHECK((phaseFromDegrees(angle) & 4095) == (expected & 4095));
        CHECK((phaseFromDegrees(-angle) & 4095) == ((0u - expected) & 4095));
    }
    detail::SceneObjects scene;
    GameJobs jobs;
    auto* object = MUST(scene.createObject("Animated"));
    detail::RectangleCache cache;
    cache.sync(scene.membershipRevision());
    cache.markEmpty(object->slot());
    const Rectangle* hit{};
    CHECK(cache.lookup(*object, hit) && !hit);
    MUST(object->addComponent<Move>());
    auto* rectangle = MUST(object->addComponent(Rectangle{12, 4}));
    cache.sync(scene.membershipRevision());
    CHECK(!cache.lookup(*object, hit));
    cache.markPlain(object->slot());
    CHECK(cache.lookup(*object, hit) && hit == rectangle);
    MUST(object->addComponent<Spin>());
    MUST(scene.tick(.01f, {}, jobs));
    auto& t = object->transform();
    CHECK(t.position.x == 1 && t.rotation.z == 90);
    DrawCommand command;
    FrameEncoder encoder(&command, 1);
    CHECK(encoder.draw(t, *rectangle));
    CHECK(command.points[0].x == 3 && command.points[0].y == -6);
    CHECK(command.points[2].x == -1 && command.points[2].y == 6);
    MUST(object->removeComponent<Move>());
    MUST(scene.tick(.01f, {}, jobs));
    CHECK(t.position.x == 1 && t.rotation.z == 180);
    object->setActive(false);
    MUST(scene.tick(.01f, {}, jobs));
    CHECK(t.rotation.z == 180);
    encoder.begin();
    CHECK(!encoder.draw(t, Rectangle{0, 4}));
    CHECK(!encoder.draw(t, Rectangle{-1, 4}));
    CHECK(!encoder.draw(t, Rectangle{1024, 1}));
    t.rotation.z = -90;
    CHECK(encoder.draw(t, *rectangle));
    CHECK(command.points[0].x == -1 && command.points[0].y == 6);
    object->setActive(true);
    MUST(object->addComponent<Move>());
    auto* still = MUST(scene.createObject("Stationary"));
    const auto id = object->id(), stillId = still->id();
    unsigned char buffer[2048]{};
    GameWriter writer(buffer, sizeof(buffer), 1);
    MUST(scene.write(writer));
    auto length = MUST(writer.finish());
    MUST(scene.destroyObject(id));
    auto* replacement = MUST(scene.createObject("Replacement"));
    MUST(scene.tick(.01f, {}, jobs));
    CHECK(replacement->transform().position.x == 0 && replacement->transform().rotation.z == 0);
    GameReader reader(buffer, length, 1);
    MUST(scene.read(reader));
    MUST(reader.finish());
    MUST(scene.tick(.01f, {}, jobs));
    auto& restored = scene.findObject(id)->transform();
    CHECK(restored.position.x == 2 && restored.rotation.z == 0);
    CHECK(scene.findObject(stillId)->transform().position.x == 0);
    MUST(scene.findObject(id)->removeComponent<Spin>());
    MUST(scene.tick(.01f, {}, jobs));
    CHECK(restored.position.x == 3 && restored.rotation.z == 0);
}

struct Marker { unsigned number{}; };
struct alignas(16) Payload { std::array<unsigned, 256> values{}; };

constexpr unsigned count = 421;
constexpr unsigned sparse[]{420, 4, 3, 16, 15, 417};
static_assert(!GameLimits::dynamic && GameLimits::objects > count);
static_assert(sizeof(Payload) * count > GameLimits::componentBytes);

void checkScene(detail::SceneObjects& scene) {
    CHECK(scene.size() == count && scene.extent() == count);
    unsigned seen{};
    scene.each<Payload>([&](const Payload&) { ++seen; });
    CHECK(seen == std::size(sparse));
    for (unsigned i = 0; i < count; ++i) {
        auto* object = scene.findObject(i + 1);
        CHECK(object && object->active() == (i != 16));
        const auto* marker = object->getComponent<Marker>();
        CHECK(marker && marker->number == i);
        const auto* payload = object->getComponent<Payload>();
        bool present{};
        for (auto index : sparse) present |= i == index;
        CHECK(bool(payload) == present);
        if (payload) {
            CHECK(reinterpret_cast<std::uintptr_t>(payload) % alignof(Payload) == 0);
            CHECK(payload->values.front() == i && payload->values.back() == count - i);
        }
    }
}
}

int main() {
    checkReplay();
    checkFontMask();
    checkAnimation();
    checkDepthOrder();
    checkProjectedMesh();
    unsigned char bytes[65536]{};
    unsigned size{};
    {
        detail::SceneObjects scene;
        for (unsigned i = 0; i < count; ++i) {
            auto* object = MUST(scene.createObject("Marker"));
            MUST(object->addComponent(Marker{i}));
        }
        for (auto index : sparse) {
            auto* object = scene.findObject(index + 1);
            auto* payload = MUST(object->addComponent<Payload>());
            payload->values.front() = index;
            payload->values.back() = count - index;
            CHECK_ERROR(object->addComponent<Payload>());
        }
        scene.findObject(17)->setActive(false);
        checkScene(scene);
        GameWriter writer(bytes, sizeof(bytes), 1);
        MUST(scene.write(writer));
        size = MUST(writer.finish());
        for (unsigned i = count; i < GameLimits::objects; ++i) MUST(scene.createObject("tail"));
        CHECK_ERROR(scene.createObject("overflow"));
        auto* last = scene.findObject(GameLimits::objects);
        MUST(last->addComponent<Payload>());
        const auto oldId = last->id();
        MUST(scene.destroyObject(oldId));
        auto* replacement = MUST(scene.createObject("new"));
        CHECK(!scene.findObject(oldId) && !replacement->getComponent<Payload>());
        MUST(replacement->addComponent<Payload>());
    }
    detail::SceneObjects restored;
    GameReader reader(bytes, size, 1);
    auto verify = reader;
    MUST(restored.verify(verify));
    MUST(verify.finish());
    MUST(restored.read(reader));
    MUST(reader.finish());
    checkScene(restored);
    const auto before = restored.membershipRevision();
    GameReader again(bytes, size, 1);
    MUST(restored.read(again));
    CHECK(restored.membershipRevision() != before);
    checkScene(restored);
    GameReader shortRead(bytes, size - 1, 1);
    CHECK_ERROR(restored.read(shortRead));
    checkScene(restored);

    bool exhausted{};
    for (unsigned i = 0; i < count; ++i) {
        auto* object = restored.findObject(i + 1);
        if (!object->getComponent<Payload>() && !object->addComponent<Payload>()) {
            CHECK(!object->getComponent<Payload>() && object->getComponent<Marker>()->number == i);
            exhausted = true;
            break;
        }
    }
    CHECK(exhausted);
    auto* tail = restored.findObject(count);
    MUST(tail->removeComponent<Payload>());
    MUST(tail->addComponent<Payload>());
    GameReader reload(bytes, size, 1);
    unsigned visited{};
    restored.each([&] {
        if (++visited != 1) return;
        for (auto id : {count, 65u, 33u}) {
            MUST(restored.destroyObject(id));
            MUST(restored.createObject("replacement"));
        }
    });
    CHECK(visited == count - 3);
    visited = 0;
    restored.each([&] {
        ++visited;
        MUST(restored.read(reload));
    });
    CHECK(visited == 1);
    MUST(reload.finish());
    checkScene(restored);
}
