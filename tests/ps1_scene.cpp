#include "Check.hpp"
#include "ArchetypeCheck.hpp"
#include <Alpha/Engine/AdaptiveUpdate.hpp>
#include <Alpha/Engine/detail/SceneObjects.hpp>
#include <Alpha/Engine/FixedMesh.hpp>
#include <Alpha/Engine/AnimationSkin.hpp>
#include <Alpha/Engine/detail/RectangleCache.hpp>
#include <Alpha/Engine/GameFrame.hpp>
#include <Alpha/Engine/GameUI.hpp>
#include <Alpha/Engine/FixedSceneSave.hpp>
#include <Alpha/Engine/SceneStorage.hpp>
#include <Alpha/Engine/FixedFont.hpp>
#include <Alpha/Engine/FixedAtlas.hpp>
#include <Alpha/Engine/detail/CompactAtlas.hpp>
#include <Alpha/Engine/detail/ArchiveStartup.hpp>
#include <Alpha/Engine/detail/DiscReadWindow.hpp>
#include <Alpha/Engine/detail/GameArenas.hpp>
#include <Alpha/Engine/detail/PackedResources.hpp>
#include <Alpha/Engine/detail/ResourcePool.hpp>
#include <Alpha/Engine/detail/GlowTexture.hpp>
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
using LimitedStorage = Levels::SceneStorage<[](std::string_view name) {
    return name == "Actor" ? 2u : 1u;
}>;
static_assert(LimitedStorage::accepts<"Actor">(2));
static_assert(!LimitedStorage::accepts<"Actor">(3));
static_assert(!LimitedStorage::accepts<"Light">(2));

struct Move {
    void Update(FixedScriptContext& ctx, float) { ctx.transform().position.x += 1; }
};
struct Spin {
    void Update(FixedScriptContext& ctx, float) { ctx.transform().rotation.z += 90; }
};

void checkRegionScript() {
    struct Guard {
        unsigned state{};
        void Awake() { state += 100; }
        void Start() { state += 10; }
        void OnEnable() { state += 1; }
        void Update(FixedScriptContext& c, float) { c.transform().position.x = float(state); }
    };
    detail::SceneObjects scene;
    GameJobs jobs;
    auto* guard = MUST(scene.createObject("Guard"));
    MUST(guard->addComponent<Guard>());
    MUST(guard->addComponent<Spin>());
    MUST(scene.tick(.1f, {}, jobs));
    CHECK(guard->transform().position.x == 111);
    unsigned char bytes[512]{};
    GameWriter out(bytes, sizeof(bytes), 3);
    MUST(guard->captureRegion(out));
    MUST(scene.destroyObject(guard->id()));
    guard = MUST(scene.createObject("Guard"));
    GameReader in(bytes, MUST(out.finish()), 3);
    MUST(guard->restoreRegion(in));
    MUST(in.finish());
    MUST(scene.tick(.1f, {}, jobs));
    CHECK(guard->transform().position.x == 112 && guard->transform().rotation.z == 180);
    MUST(guard->removeComponent<Guard>());
    MUST(scene.tick(.1f, {}, jobs));
    CHECK(guard->transform().rotation.z == 270);
}

void checkDeferredStorage() {
    using Scene = BasicScene<detail::ScenePolicy<32, false, 32, unsigned>, unsigned>;
    Scene scene;
    auto* object = scene.createObject();
    CHECK(object);
    auto* value = object->addComponent(42u);
    CHECK(value);
    CHECK_ERROR(saveFixedScene(scene, value, 128));
    CHECK(*value == 42);
    unsigned char bytes[128];
    const auto size = MUST(saveFixedScene(scene, bytes, sizeof(bytes)));
    Scene loaded;
    MUST(loadFixedScene(loaded, bytes, size));
    auto* copy = loaded.findObject(object->id());
    CHECK(copy && copy->getComponent<unsigned>() && *copy->getComponent<unsigned>() == 42);
}

void checkResourceLists() {
    auto& pool = detail::gameArenas().pool;
    auto& arena = detail::resourceArena();
    const auto initial = pool.used();
    constexpr unsigned limit = GameLimits::resources + 4;
    using List = packed::List<unsigned, limit, true>;
    {
        List items;
        CHECK(items.empty() && items.begin() == items.end() && pool.used() == initial);
        auto* guard = arena.allocate(pool.available() - 32);
        CHECK(guard && !items.try_push_back(1) && items.valid() && items.empty());
        arena.release(guard);
        CHECK(items.insert(items.begin(), {7, 8}) && items.size() == 2);
        const auto used = pool.used();
        CHECK(used > initial);
        List copy = items;
        CHECK(copy == items && copy.data() != items.data() && pool.used() == used);
        CHECK(!copy.resize(limit) && copy == items);
        CHECK(copy.resize(limit - 2) && copy[0] == 7 && copy[1] == 8);
        List full;
        CHECK(!full.resize(1));
        full = static_cast<List&&>(copy);
        CHECK(copy.empty() && full[1] == 8);
        items.clear();
        CHECK(full[0] == 7 && pool.used() == used);
        full.clear();
        CHECK(pool.used() == initial);
        CHECK(items.resize(limit) && items[0] == 0 && !items.resize(limit + 1));
    }
    CHECK(pool.used() == initial);
}

void checkCanvasStorage() {
    using namespace UI;
    auto& pool = detail::gameArenas().pool;
    const auto initial = pool.used();
    {
        GameCanvas canvas;
        auto* root = canvas.createObject();
        CHECK(root && root->addComponent(RectTransform{.width=240, .height=120}));
        CHECK(pool.used() == initial);
        auto* grid = root->addComponent(Grid{.gap=2, .minCellWidth=44});
        CHECK(grid && pool.used() > initial);
        auto* reserve = detail::resourceArena().allocate(pool.available() - 128);
        CHECK(reserve && !root->addComponent<Brush>() && !root->getComponent<Brush>());
        CHECK(root->getComponent<Grid>() == grid && grid->gap == 2);
        detail::resourceArena().release(reserve);
        CHECK(root->addComponent<Brush>());
        GameCanvas::Object* children[GameLimits::widgets - 1]{};
        unsigned allocated{};
        for (auto& child : children) {
            child = canvas.createObject();
            CHECK(child && child->addComponent(RectTransform{.parent=root->id(), .height=10}));
            CHECK(child->addComponent<Icon>());
            if (!allocated) allocated = pool.used();
            CHECK(pool.used() == allocated);
        }
        CHECK(!canvas.createObject());
        auto fill = [](int, int, int, int, unsigned) { return true; };
        CHECK(children[0]->addComponent<Button>());
        MUST(canvas.frame(320, 240, {}, fill));
        CHECK(canvas.focus() == children[0]->id());
        CHECK(children[0]->removeComponent<Button>());
        for (unsigned i = 0; i < 32; ++i) {
            MUST(canvas.frame(320, 240, {}, fill));
            CHECK(!canvas.focus() && pool.used() == allocated);
        }
        for (auto* child : children) CHECK(canvas.destroyObject(*child));
        CHECK(root->getComponent<Grid>() == grid);
        CHECK(canvas.destroyObject(*root) && pool.used() == initial);
        GameCanvas::Journal journal;
        CHECK_ERROR(canvas.withRollback(journal, [&]() -> Status {
            auto* widget = canvas.createObject();
            CHECK(widget && widget->addComponent<Flow>());
            return fail("Rollback");
        }));
        CHECK(!canvas.size() && pool.used() == initial);
        auto* widget = canvas.createObject();
        CHECK(widget && widget->addComponent<Row>());
    }
    CHECK(pool.used() == initial);
}

void checkArenas() {
    alignas(std::max_align_t) unsigned char storage[4096];
    detail::GameArenas empty(nullptr, 4096);
    CHECK(!empty.resources.allocate(1) && !empty.pool.capacity());
    detail::GameArenas memory(storage + 1, sizeof(storage) - 1);
    const auto capacity = memory.pool.capacity();
    CHECK(capacity && capacity < sizeof(storage));
    CHECK(!memory.frame.allocate(0) && !memory.scene.allocate(~0u));
    auto* image = static_cast<unsigned char*>(memory.resources.allocate(301));
    CHECK(image && reinterpret_cast<std::uintptr_t>(image) % alignof(std::max_align_t) == 0);
    std::memset(image, 17, 301);
    auto* old = memory.scene.allocate(700);
    auto* pending = memory.scene.allocate(700);
    auto* second = memory.resources.allocate(100);
    CHECK(old && pending && second);
    const auto retained = memory.pool.used();
    memory.scene.release(image);
    CHECK(memory.pool.used() == retained);
    for (unsigned i = 0; i < 1000; ++i) {
        CHECK(memory.frame.allocate(511) && memory.frame.allocate(123));
        CHECK(!memory.frame.allocate(capacity));
        memory.frame.reset();
        CHECK(!memory.frame.used() && memory.pool.used() == retained);
    }
    CHECK(memory.pool.peak() == retained + memory.frame.peak());
    memory.scene.release(old);
    CHECK(memory.scene.allocate(700) == old);
    memory.scene.reset();
    CHECK(!memory.scene.used() && memory.resources.used() == memory.pool.used());
    for (unsigned i = 0; i < 301; ++i) CHECK(image[i] == 17);
    memory.resources.release(image);
    memory.resources.release(second);
    CHECK(memory.pool.available() == capacity);
    CHECK(memory.scene.allocate(capacity - 64));
    memory.scene.reset();
    CHECK(memory.pool.available() == capacity);
}

void checkPackedValueBuffer() {
    struct Stream {
        unsigned bytes;
        bool broken{};
        unsigned size() const { return bytes; }
        Result<unsigned> read(void* data, unsigned size) {
            CHECK(size == bytes && data && !(reinterpret_cast<std::uintptr_t>(data) & 3));
            if (broken) return fail("Read failed");
            std::memset(data, 37, size);
            return size;
        }
    } stream{7};
    auto& arena = detail::resourceArena();
    auto& pool = detail::gameArenas().pool;
    const auto initial = arena.used();
    auto decode = [&](const void* data, unsigned size) -> Status {
        CHECK(size == stream.bytes && arena.used() > initial);
        CHECK(arena.used() - initial <= size + 64);
        if (size) CHECK(static_cast<const unsigned char*>(data)[size - 1] == 37);
        return {};
    };
    MUST(detail::readPackedValue(stream, decode));
    CHECK(arena.used() == initial);
    stream = {GameLimits::resourceBytes};
    MUST(detail::readPackedValue(stream, decode));
    CHECK(arena.used() == initial);
    stream = {GameLimits::resourceBytes + 1};
    CHECK_ERROR(detail::readPackedValue(stream, decode));
    stream = {16, true};
    CHECK_ERROR(detail::readPackedValue(stream, decode));
    CHECK(arena.used() == initial);
    stream = {128};
    auto reject = [](const void*, unsigned) -> Status { return fail("Decode failed"); };
    CHECK_ERROR(detail::readPackedValue(stream, reject));
    CHECK(arena.used() == initial);
    auto* guard = arena.allocate(pool.available() - 64);
    CHECK(guard);
    CHECK_ERROR(detail::readPackedValue(stream, decode));
    arena.release(guard);
    CHECK(arena.used() == initial);
}

void checkFrameLifetime() {
    auto& arenas = detail::gameArenas();
    auto* occupied = arenas.scene.allocate(arenas.pool.available() - 64);
    CHECK(occupied);
    FixedMeshRenderer<4, 4, true> renderer;
    CHECK_ERROR(renderer.begin(320, 240));
    CHECK(!arenas.frame.used());
    FixedAtlas<1, detail::CompactAtlas> atlas;
    std::uint16_t pixels[64]{};
    CHECK_ERROR(atlas.insert({pixels, 8, 8, 1}));
    CHECK(!atlas.size() && !arenas.resources.used());
    arenas.scene.release(occupied);
    auto* scene = arenas.scene.allocate(16);
    CHECK(scene);
    const auto retained = arenas.pool.used();
    for (unsigned i = 0; i < 100; ++i) {
        MUST(renderer.begin(320, 240));
        const auto bytes = arenas.frame.used();
        CHECK(bytes);
        MUST(renderer.begin(320, 240));
        CHECK(arenas.frame.used() == bytes);
        ModelVertex vertices[]{{20,20,8192}, {40,20,16384}, {20,40,24576}};
        constexpr unsigned indices[]{0,1,2};
        MUST(renderer.draw({}, vertices, indices, i));
        DrawCommand command{};
        FrameEncoder output(&command, 1);
        MUST(renderer.submit(output));
        CHECK(output.frame().count == 1 && command.color == i && !command.mapping.mapped);
        renderer.endFrame();
        CHECK(!arenas.frame.used() && arenas.pool.used() == retained);
    }
    arenas.scene.release(scene);
    CHECK(!arenas.pool.used());
}

struct IndexedImage {
    unsigned width, height, entries;
    const std::uint8_t* indices;
    unsigned revision{1};
    mutable unsigned offset{};
    bool packed{};
    Status readPixels(std::uint16_t* out, unsigned count) const {
        for (unsigned i = 0; i < count; ++i) out[i] = i ? 0x8000 | i : 0;
        return {};
    }
    bool readIndices(std::uint8_t* out, unsigned count) const {
        if (!indices) return false;
        std::memcpy(out, indices + offset, count);
        offset += count;
        return true;
    }
};

void checkPaletteRows() {
    static_assert(detail::PaletteRow(2).bytes(256) == 32);
    static_assert(detail::PaletteRow(16).bytes(255) == 128);
    static_assert(detail::PaletteRow(32).bytes(256) == 160);
    static_assert(detail::PaletteRow(256).bytes(256) == 256);
    std::uint8_t indices[3 * 256];
    std::uint8_t packed[3 * 256];
    std::uint16_t row[256];
    for (unsigned entries = 1; entries <= 256; ++entries) {
        for (unsigned width : {1u, 7u, 8u, 9u, 63u, 255u, 256u}) {
            for (unsigned i = 0; i < width * 3; ++i)
                indices[i] = (i * 73 + entries - 1) % entries;
            FixedAtlas<1, detail::CompactAtlas> atlas;
            MUST(atlas.insert(IndexedImage{width, 3, entries, indices}));
            FixedAtlas<1, detail::CompactAtlas> direct;
            const detail::PaletteRow layout(entries);
            for (unsigned y = 0; y < 3; ++y)
                layout.pack(indices + y * width, width, packed + y * layout.bytes(width));
            MUST(direct.insert(IndexedImage{width, 3, entries, packed, 1, 0, true}));
            for (unsigned y = 0; y < 3; ++y) {
                atlas.page(0).copyRow(y, row);
                std::uint16_t decoded[256];
                direct.page(0).copyRow(y, decoded);
                CHECK(!std::memcmp(row, decoded, sizeof(row)));
                for (unsigned x = 0; x < width; ++x) {
                    const auto index = indices[y * width + x];
                    CHECK(row[x] == (index ? 0x8000 | index : 0));
                }
                if (width < 256) CHECK(!row[width]);
            }
        }
    }
    FixedAtlas<1, detail::CompactAtlas> invalid;
    const std::uint8_t bad[]{0xff};
    CHECK_ERROR(invalid.insert(IndexedImage{1, 1, 3, bad, 1, 0, true}));
    CHECK_ERROR(invalid.insert(IndexedImage{1, 1, 1, bad, 1, 0, true}));
    CHECK_ERROR(invalid.insert(IndexedImage{1, 1, 4, nullptr, 1, 0, true}));
    CHECK(!invalid.size());
}

void checkGlowTexture() {
    const auto& arena = detail::resourceArena();
    const auto before = arena.used();
    FixedAtlas<1, detail::CompactAtlas> atlas;
    MUST(atlas.insert(detail::GlowTexture{}));
    CHECK(arena.used() - before < 3072);
    std::uint16_t row[256];
    for (int y = -32; y < 32; ++y) {
        atlas.page(0).copyRow(y + 32, row);
        for (int x = -32; x < 32; ++x) {
            const int t = std::max(0, 1024 - x * x - y * y);
            CHECK(row[x + 32] == pixel(0x010101 * ((t * t * 255) >> 20)));
        }
        CHECK(!row[64]);
    }
}

void checkDiscWindow() {
    using Window = detail::DiscReadWindow;
    Window window(22);
    unsigned calls = 0, checks = 0;
    bool rejectBatch = false;
    unsigned corrupt = ~0u;
    auto read = [&](unsigned sector) {
        auto fetch = [&](unsigned first, unsigned count, unsigned char* dst) {
            ++calls;
            CHECK(count && first + count <= 22);
            for (unsigned i = 0; i < count; ++i)
                std::memset(dst + i * Window::sectorBytes, first + i, Window::sectorBytes);
            return !rejectBatch || count == 1;
        };
        const auto* data = window.read(sector, fetch, [&](const unsigned char* bytes) {
            ++checks;
            return bytes[0] != corrupt;
        });
        if (!data) return false;
        CHECK(data[0] == sector && data[Window::sectorBytes - 1] == sector);
        return true;
    };
    CHECK(read(3) && read(0) && calls == 1);
    CHECK(read(3) && read(0) && checks == 2);
    CHECK(read(4) && read(4 + Window::dataCapacity - 1) && read(2) && read(5) && calls == 2);
    CHECK(read(4) && read(2) && checks == 6);
    rejectBatch = true;
    CHECK(read(13) && calls == 4);
    rejectBatch = false;
    CHECK(read(5) && calls == 5);
    CHECK(read(20) && read(21) && !read(22) && calls == 6);
    corrupt = 7;
    CHECK(!read(7) && !read(7));
    corrupt = 1;
    CHECK(read(7) && !read(1));
    corrupt = 3;
    CHECK(!read(3));
    rejectBatch = true;
    CHECK(read(2) && !read(3) && read(7));
    Window small(1);
    CHECK(small.read(0, [](unsigned first, unsigned count, unsigned char* bytes) {
        CHECK(!first && count == 1);
        bytes[0] = 42;
        return true;
    }, [](const unsigned char* data) { return *data == 42; }));
}

namespace startup {
struct FirstScene {
    static consteval bool startupContains(std::string_view type) { return type == "Sprite"; }
};
struct Sprites { static constexpr auto bufferedArchiveFor = "Sprite"; };
struct Later { static constexpr auto bufferedArchiveFor = "Terrain"; };
struct Idle {};
static_assert(detail::needsBufferedArchive<FirstScene, Later, Sprites>());
static_assert(!detail::needsBufferedArchive<FirstScene, Idle, Later>());
static_assert(!detail::needsBufferedArchive<Idle, Sprites>());
static_assert(detail::DiscLocation{1, 2048, 0}.valid());
static_assert(!detail::DiscLocation{0, 2048, 0}.valid());
static_assert(!detail::DiscLocation{1, 2049, 0}.valid());
static_assert(!detail::DiscLocation{detail::DiscLocation::sectorLimit, 2048, 0}.valid());
}

void checkDiscDirectory() {
    using Window = detail::DiscReadWindow;
    detail::DiscDirectory directory;
    auto& arena = detail::resourceArena();
    const unsigned initial = arena.used();
    constexpr unsigned bytes = 12 * Window::sectorBytes;
    unsigned submitted = 0, completed = 0;
    unsigned char* buffer = nullptr;
    auto submit = [&](unsigned count, unsigned char* data) {
        CHECK(count == Window::directoryCapacity);
        ++submitted;
        buffer = data;
        return true;
    };
    auto complete = [&] {
        CHECK(arena.used() > initial);
        ++completed;
        std::memset(buffer, 42, Window::sectorBytes * Window::directoryCapacity);
        return true;
    };
    CHECK(!directory.begin(0, submit));
    CHECK(!directory.begin(bytes, [](unsigned, unsigned char*) { return false; }));
    CHECK(!directory.finish(true, complete) && !completed && arena.used() == initial);
    CHECK(directory.begin(bytes, submit));
    CHECK(!directory.begin(bytes, submit) && submitted == 1);
    CHECK(!directory.finish(false, complete) && completed == 1 && arena.used() == initial);
    CHECK(directory.begin(bytes, submit));
    CHECK(!directory.finish(true, [] { return false; }) && arena.used() == initial);
    CHECK(directory.begin(Window::sectorBytes, [](unsigned count, unsigned char*) { return count == 1; }));
    CHECK(!directory.finish(false, [] { return true; }) && arena.used() == initial);
    CHECK(directory.begin(bytes, submit));
    const auto allocated = arena.used();
    auto* window = directory.finish(true, complete);
    CHECK(window && arena.used() == allocated);
    CHECK(!directory.finish(false, complete) && completed == 2 && arena.used() == allocated);
    unsigned reads = 0, checks = 0;
    auto read = [&](unsigned sector) {
        return window->read(sector, [&](unsigned first, unsigned count, unsigned char* dst) {
            CHECK(first == 0 && count == Window::directoryCapacity);
            ++reads;
            std::memset(dst, 42, count * Window::sectorBytes);
            return true;
        }, [&](const unsigned char* data) {
            ++checks;
            return *data == 42;
        });
    };
    CHECK(read(0) == buffer && read(0) && read(2) && !reads && checks == 2);
    buffer[Window::sectorBytes] = 0;
    CHECK(!read(1) && !reads && checks == 3);
    CHECK(read(1) && reads == 1 && checks == 4);
    arena.release(window);
    CHECK(arena.used() == initial);
}

void checkCompactAtlas() {
    using Atlas = FixedAtlas<3, detail::CompactAtlas>;
    static_assert(sizeof(Atlas) < 2048);
    Atlas atlas;
    CHECK(!atlas.page(0).valid());
    const std::uint8_t indices[]{1, 15, 0, 0, 2, 3};
    detail::CompactAtlas::Image* cached{};
    {
        Atlas next;
        {
            Atlas previous;
            MUST(previous.insert(IndexedImage{3, 2, 16, indices}, &cached));
            MUST(previous.insert(IndexedImage{3, 2, 16, nullptr}, &cached));
            CHECK(cached && cached->users == 2);
            auto& arenas = detail::gameArenas();
            auto* occupied = arenas.scene.allocate(arenas.pool.available() - sizeof(std::max_align_t));
            CHECK(occupied);
            CHECK_ERROR(next.insert(detail::CompactAtlas::Resident{*cached}));
            CHECK(!next.size() && cached && cached->users == 2);
            arenas.scene.release(occupied);
            MUST(next.insert(detail::CompactAtlas::Resident{*cached}));
            CHECK(cached->users == 3);
        }
        CHECK(cached && cached->users == 1);
        std::uint16_t shared[256];
        next.page(0).copyRow(0, shared);
        CHECK(shared[1] == 0x800f);
        CHECK_ERROR(next.insert(IndexedImage{3, 2, 16, nullptr, 2}, &cached));
        CHECK(cached && cached->revision == 1);
        MUST(next.insert(IndexedImage{3, 2, 16, indices, 2}, &cached));
        CHECK(cached && cached->revision == 2);
    }
    CHECK(!cached);
    CHECK_ERROR(atlas.insert(IndexedImage{3, 2, 15, indices}));
    CHECK(!atlas.size());
    MUST(atlas.insert(IndexedImage{3, 2, 16, indices}));
    const auto first = atlas.page(0);
    CHECK(first.valid());
    CHECK_ERROR(atlas.insert(IndexedImage{3, 2, 16, nullptr}));
    CHECK(atlas.page(0) == first);
    const std::uint8_t full[]{255, 16, 0, 1};
    auto next = MUST(atlas.insert(IndexedImage{2, 2, 256, full}));
    CHECK(next.area.u == 3 && next.area.v == 0);
    CHECK(atlas.page(0).revision != first.revision);
    std::uint16_t row[256];
    first.copyRow(0, row);
    CHECK(row[0] == 0x8001 && row[1] == 0x800f && !row[2] && !row[3]);
    atlas.page(0).copyRow(0, row);
    CHECK(row[3] == 0x80ff && row[4] == 0x8010 && !row[5]);
    atlas.page(0).copyRow(1, row);
    CHECK(!row[0] && row[1] == 0x8002 && row[2] == 0x8003 && !row[3] && row[4] == 0x8001);
    auto invalid = first;
    invalid.source = nullptr;
    CHECK(!invalid.valid());
    invalid = first;
    invalid.pixels = row;
    CHECK(!invalid.valid());
    std::array<std::uint16_t, 256 * 256> raw;
    for (unsigned i = 0; i < raw.size(); ++i) raw[i] = i;
    CHECK(MUST(atlas.insert({raw.data(), 256, 256, 1})).page == 1);
    for (unsigned y = 0; y < 256; ++y) {
        atlas.page(1).copyRow(y, row);
        CHECK(!std::memcmp(row, raw.data() + y * 256, sizeof(row)));
    }
    std::array<std::uint8_t, 256 * 256 * 4> rgba;
    atlas.page(0).copyRgba(rgba.data());
    CHECK(rgba[0] == 8 && rgba[3] == 255 && !rgba[11]);
    CHECK(MUST(atlas.insert(atlas.page(0))).page == 2);
    CHECK_ERROR(atlas.insert(atlas.page(0)));
    atlas.page(2).copyRow(1, row);
    CHECK(row[1] == 0x8002 && row[4] == 0x8001);
}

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

void checkDrawOrder() {
    DrawCommand commands[6]{};
    for (unsigned i = 0; i < 6; ++i) commands[i].color = i;
    RenderFrame source{{}, commands, 6};
    source.order = {1, 4, 5};
    GameFrame target;
    target.begin();
    MUST(target.append(source));
    constexpr unsigned expected[]{0, 4, 1, 2, 3, 5};
    for (unsigned i = 0; i < 6; ++i)
        CHECK(target.frame().commands[i].color == expected[i]);
    source.order = {3, 2, 5};
    CHECK_ERROR(target.append(source));
    source.order = {0, 2, 7};
    CHECK_ERROR(target.append(source));
    CHECK(target.frame().count == 6);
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

void checkAdaptiveBands() {
    using Band = AdaptiveView::Band;
    for (float fov : {15.f, 58.f, 91.f, 165.f}) {
        AdaptiveView view({{-.123f, 2.07f, 6.22f}}, {fov}, 4.f / 3, 2);
        auto check = [&](Vec3 p, float close, float distant, float radius, unsigned layers) {
            const auto d = view.distanceSquared(p);
            Band expected = Band::Full;
            if (d > close * close && std::isfinite(d)) {
                if (!view.visible(p, radius, layers)) expected = Band::Hidden;
                else if (d >= distant * distant) expected = Band::Distant;
            }
            CHECK(view.classify(p, close, distant, radius, layers) == expected);
        };
        for (int z = -140; z <= 132; z += 2)
            for (int x = -135; x <= 130; x += 3)
                for (float radius : {0.f, 1.5f, 3.13f}) {
                    const Vec3 p{float(x), .012f * (x + z), z + .217f};
                    check(p, 8, 24, radius, 2);
                    check(p, 0, 16, radius, 1);
                    const float threshold = std::sqrt(view.distanceSquared(p));
                    check(p, 0, threshold, radius, 2);
                    check(p, threshold, threshold, radius, 1);
                }
    }
}

void checkFastProjection() {
    using detail::BoxProjection;
    using Result = BoxProjection::Result;
    static_assert(BoxProjection::outside({321,40},{320,10},{331,16}));
    static_assert(!BoxProjection::outside({321,40},{319,10},{331,16}));
    BoxProjection box;
    Transform pose{};
    auto project = [&](float distance) { return box.project(pose, {0,0,distance}, 180, .1f, 64); };
    CHECK(project(5) == Result::Ready);
    for (unsigned i=0;i<8;++i) {
        const float z = i<4 ? 4.5f : 5.5f;
        const float offset = 90/z;
        const auto p = box.corner(i);
        CHECK(box.depth(i)==int(z*4096));
        CHECK(std::abs(p.x - 160 - ((i%4==1 || i%4==2) ? offset : -offset)) < .51f);
        CHECK(std::abs(p.y - 120 - (i&2 ? -offset : offset)) < .51f);
    }
    CHECK(project(-4)==Result::Outside);
    CHECK(project(.4f)==Result::Clip);
    CHECK(project(64)==Result::Clip);
    pose.rotation.y=90;
    CHECK(project(5)==Result::Ready && box.depth(0)<box.depth(1));
    pose.rotation.x=1;
    CHECK(project(5)==Result::Clip);
    pose.rotation={};
    pose.position.x=8;
    CHECK(project(5)==Result::Outside);
    pose.scale.y=64;
    CHECK(project(5)==Result::Clip);
    // Compare whole-side culling with the signed area of each triangle.
    constexpr unsigned sides[][6]{{0,1,2,0,2,3}, {1,5,6,1,6,2}, {5,4,7,5,7,6},
                                  {4,0,3,4,3,7}, {3,2,6,3,6,7}, {4,5,1,4,1,0}};
    FixedMeshRenderer<8,12> renderer;
    for (float height : {-1.f, -.001f, 0.f, .001f, 1.f}) {
        for (int yaw = -180; yaw <= 180; yaw += 5) {
            Transform t{};
            t.scale.y = height;
            t.rotation.y = float(yaw);
            MUST(renderer.begin(320, 240, {.position={0,0,5}}, {.verticalFov=90}));
            CHECK(box.project(t, {0,0,5}, 120, .1f, 4096) == Result::Ready);
            unsigned expected{}, mask{}, drawn{};
            for (unsigned i=0; i<6; ++i) {
                for (unsigned k : {0u,3u}) {
                    auto a = box.corner(sides[i][k]), b = box.corner(sides[i][k+1]), c = box.corner(sides[i][k+2]);
                    if ((b.x-a.x)*(c.y-a.y) < (b.y-a.y)*(c.x-a.x)) {
                        ++expected;
                        mask |= 1u << i;
                    }
                }
            }
            auto shade = [&](const auto&, unsigned side) { drawn |= 1u << side; return 0xffffffu; };
            Status result{};
            CHECK(renderer.tryBox(t, sides, shade, result));
            CHECK(result && drawn == mask && renderer.size() == expected);
        }
    }
    for (float depth : {1.f,6.999f,7.f,13.99f,14.f,512.f,4095.f}) {
        const detail::FarProjection lens(depth);
        CHECK(lens.scale(depth)<7 && lens.restore(lens.scale(depth))==depth);
        CHECK(lens.scale(-depth)==-lens.scale(depth));
        CHECK(lens.scale(0)==0);
    }
}

void checkFlatSkin() {
    using namespace Animation;
    Matrix joints[2]{};
    joints[0].origin = {1,2,3};
    joints[1].x = {0,1,0};
    joints[1].y = {-1,0,0};
    const ModelVertex input[]{{1,2,3,1,0,0,.5f,1},{2,3,4,1,0,0,1,0},{1,1,1,1,0,0,0,.75f}};
    Weights weights[]{{{0},{1}},{{1},{1}},{{0,1},{.25f,.75f}}};
    Skin skin{.weights=weights,.vertices=input};
    ModelVertex lit[3], flat[3];
    CHECK(skin.deform(joints,lit));
    CHECK(skin.deform<false>(joints,flat));
    for (unsigned i=0;i<3;++i) {
        CHECK(flat[i].x==lit[i].x && flat[i].y==lit[i].y && flat[i].z==lit[i].z);
        CHECK(flat[i].u==lit[i].u && flat[i].v==lit[i].v);
    }
    weights[0].joints[0]=2;
    CHECK(!skin.deform<false>(joints,flat));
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

void checkRecycledPages() {
    struct alignas(32) Second { unsigned data[256]; };
    struct alignas(16) Large { unsigned data[448]; };
    detail::SceneObjects scene;
    for (unsigned i = 0; i < GameLimits::objects; ++i) MUST(scene.createObject("page"));
    auto* first = scene.findObject(1);
    auto* neighbour = scene.findObject(2);
    auto* kept = MUST(neighbour->addComponent<Payload>());
    kept->values.front() = 42;
    unsigned pages{};
    for (unsigned i = 1; i <= GameLimits::objects; i += 4) {
        if (!scene.findObject(i)->addComponent<Payload>()) break;
        ++pages;
    }
    CHECK(pages > 4 && pages * 4 < GameLimits::objects);
    CHECK_ERROR(first->addComponent<Second>());
    for (unsigned i = 0; i < pages; ++i) MUST(scene.findObject(i * 4 + 1)->removeComponent<Payload>());
    for (unsigned i = 0; i < pages - 2; ++i) {
        auto* next = MUST(scene.findObject(i * 4 + 1)->addComponent<Second>());
        CHECK(reinterpret_cast<std::uintptr_t>(next) % alignof(Second) == 0);
    }
    CHECK(neighbour->getComponent<Payload>() == kept && kept->values.front() == 42);
    for (unsigned i = 0; i < pages - 2; ++i) MUST(scene.destroyObject(i * 4 + 1));
    auto* big = MUST(scene.findObject(3)->addComponent<Large>());
    CHECK(big && neighbour->getComponent<Payload>() == kept && kept->values.front() == 42);
}

constexpr unsigned count = 421;
constexpr unsigned sparse[]{420, 4, 3, 16, 15, 417};
static_assert(!GameLimits::dynamic && GameLimits::objects > count);
static_assert(sizeof(Payload) * count > GameLimits::componentBytes);

void checkScene(detail::SceneObjects& scene) {
    CHECK(scene.size() == count && scene.extent() == count);
    unsigned objects{}, visible{};
    std::as_const(scene).each<detail::SceneObject>([&](const auto&) { ++objects; });
    scene.eachVisible<detail::SceneObject>([](unsigned id) { return id != 2; }, [&](auto& object) {
        CHECK(object.id() != 2);
        ++visible;
    });
    CHECK(objects == count && visible + 1 == objects);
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
    GameJobs serialJobs;
    CHECK(test::checkArchetype(serialJobs));
    checkRegionScript();
    checkArenas();
    checkPackedValueBuffer();
    checkRecycledPages();
    checkResourceLists();
    checkDeferredStorage();
    checkCanvasStorage();
    checkFrameLifetime();
    checkReplay();
    checkDrawOrder();
    checkFontMask();
    checkPaletteRows();
    checkGlowTexture();
    checkDiscWindow();
    checkDiscDirectory();
    checkCompactAtlas();
    CHECK(!detail::gameArenas().pool.used());
    checkAnimation();
    checkDepthOrder();
    checkProjectedMesh();
    checkFastProjection();
    checkAdaptiveBands();
    checkFlatSkin();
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
