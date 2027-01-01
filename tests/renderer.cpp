#include "Check.hpp"
#include "Fields.hpp"
#include <Alpha/Engine/Authoring/DebugStream.hpp>
#include <Alpha/Engine/Drawable.hpp>
#if ALPHA_TEST_SLANG
#include <Alpha/Engine/AnimationSkin.hpp>
#endif
#include <Alpha/Engine/Lighting3D.hpp>
#include <Alpha/Engine/LightBaker3D.hpp>
#include <Alpha/Engine/Frame.hpp>
#include <Alpha/Engine/FrameCapture.hpp>
#include <Alpha/Contracts/Rectangle.hpp>
#include <Alpha/Engine/Material.hpp>
#include <Alpha/Engine/MeshRenderer.hpp>
#include <Alpha/Engine/Primitive3D.hpp>
#include <Alpha/Engine/RenderQuality.hpp>
#include <Alpha/Engine/RenderInterpolation.hpp>
#include <Alpha/Engine/Runtime.hpp>
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_opengl.h>
#include <SDL3/SDL_video.h>
#include <bit>
#include <iostream>
#include <vector>

using namespace Alpha::Engine;

namespace {
void writeTexture(const std::filesystem::path& root, unsigned char green) {
    const unsigned char bmp[]{
        'B','M',62,0,0,0, 0,0,0,0,54,0,0,0,
        40,0,0,0,1,0,0,0,2,0,0,0,1,0,24,0,
        0,0,0,0,8,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
        255,green,0,0,0,0,255,0
    };
    MUST(writeDocumentFile(root / "tile.bmp", {reinterpret_cast<const char*>(bmp), sizeof(bmp)}));
}

void writeGraphics(const std::filesystem::path& root) {
#if ALPHA_TEST_FXAA
    MUST(writeDocumentFile(root / "fxaa.ashader", MUST(readDocumentFile("fxaa.ashader"))));
#endif
    constexpr auto profile = R"({
        "background":[0.05,0.1,0.2,1],
        "passes":[
            {"space":"screen","layer":"backdrop"},
            {"space":"world"},
            {"space":"screen","layer":"default"}
        ],
        "effects":[)"
#if ALPHA_TEST_FXAA
        R"({"shader":"fxaa","params":[0.125,0.03125,8,1]},
           {"name":"middle","shader":"fxaa","params":[0.25,0.0625,4,1]},
           {"shader":"fxaa","params":[0.125,0.03125,8,1]})"
#endif
        "]}";
    MUST(writeDocumentFile(root / "graphics.json", profile));
    MUST(writeDocumentFile(root / "views.json", R"({"passes":[
        {"target":"screen","input":"present"},
        {"target":"present","cameraChannel":0,"textures":["rear","top"],
         "draws":[{"layer":"default","space":"screen"},{"space":"world"}]},
        {"target":"rear","cameraChannel":2,"space":"world","resolution":[128,128]},
        {"target":"top","cameraChannel":0,"space":"world","mask":1}
    ]})"));
    MUST(writeDocumentFile(root / "flat.mat", R"({"r":0.5, "blend":"opaque"})"));
    MUST(writeDocumentFile(root / "flat.json",
        R"({"passes":[{"space":"world","material":"flat.mat"},{"space":"screen","layer":"default"}]})"));
#if ALPHA_TEST_GRAPH
    for (const auto* name : {"shadow.ashader", "composite.ashader", "buffer.compute.ashader",
                             "readback.compute.ashader", "split.compute.ashader"})
        MUST(writeDocumentFile(root / name, MUST(readDocumentFile(name))));
    MUST(writeDocumentFile(root / "graph.json", R"({
        "background":[0.05,0.1,0.2,1],
        "passes":[
            {"target":"screen","inputs":["rgb","luma"],"shader":"composite","params":[0.25,0,0,0]},
            {"type":"compute","name":"split","input":"restored","targets":["rgb","luma"],
             "shader":"split.compute","fallback":["fxaa","fxaa"],"params":[0.125,0.03125,8,1]},
            {"type":"compute","input":"pixels","target":"restored","shader":"readback.compute",
             "fallback":"fxaa","params":[0.125,0.03125,8,1]},
            {"type":"compute","input":"combined","target":"pixels","shader":"buffer.compute",
             "fallback":"fxaa","params":[0.125,0.03125,8,1]},
            {"target":"combined","shader":"composite","params":[0.25,0,0,0],
             "inputs":{"glow":"tapB","albedo":"scene"}},
            {"target":"scene","type":"scene","input":"depth",
             "draws":[{"space":"world"},{"space":"screen","layer":"default"}]},
            {"target":"depth","type":"depth","shader":"shadow","resolution":[256,256],
             "camera":{"position":[1,2,5],"verticalFov":75}},
            {"target":"back","scale":0.5,
             "draws":[{"space":"screen","layer":"backdrop"},{"space":"screen","layer":"default"}]},
            {"target":"tapA","type":"fullscreen","input":"back","scale":0.5},
            {"target":"tapB","type":"fullscreen","input":"tapA","scale":0.5}
        ]
    })"));
#endif
}

void checkGpuPasses(const FrameProfiler& timings, GraphicsBackend backend) {
    const auto& frame = timings.gpuHistory();
    const auto count = timings.gpuHistory(GpuPass::Geometry).count;
    if (backend == GraphicsBackend::Vulkan) CHECK(count == frame.count);
    CHECK(count <= frame.count);
    for (unsigned i = 0; i < count; ++i) {
        float sum{};
        for (unsigned pass = 0; pass < static_cast<unsigned>(GpuPass::Count); ++pass) {
            const auto& series = timings.gpuHistory(static_cast<GpuPass>(pass));
            CHECK(series.count == count && series[i] >= 0);
            sum += series[i];
        }
        CHECK(std::abs(sum - frame[frame.count - count + i]) < .002f);
    }
}

// Read every pixel, including the first and last ranges of each upload. A
// successful swap or a correct total sample count can still hide stale UI.
void checkSpriteFrames(GraphicsBackend backend, const std::filesystem::path& root, char** argv) {
    std::array<char,74> cube{'B','M',74,0,0,0, 0,0,0,0,54,0,0,0,
        40,0,0,0,6,0,0,0,1,0,0,0,1,0,24,0,0,0,0,0,20};
    cube[54+4*3+1] = char(255);
    MUST(writeDocumentFile(root / "reflection.bmp", {cube.data(),cube.size()}));
    // Two white texels, one below and one above the leaf's alpha threshold.
    std::array<char,62> mask{'B','M',62,0,0,0, 0,0,0,0,54,0,0,0,
        40,0,0,0,2,0,0,0,1,0,0,0,1,0,32,0,0,0,0,0,8};
    std::fill(mask.begin()+54,mask.end(),char(255));
    mask[57]=64;
    MUST(writeDocumentFile(root / "mask.bmp", {mask.data(),mask.size()}));
#if ALPHA_TEST_SLANG
    MUST(writeDocumentFile(root / "skin.ashader", MUST(readDocumentFile("skin.ashader"))));
#endif
    Authoring::DebugStream display;
    MUST(display.create(Authoring::DebugStream::location()));
    constexpr unsigned width = 128, height = 72;
    Config config{.workers = 2, .assetRoot = root, .width = width, .height = height};
    config.graphics.backend = backend;
    auto runtime = MUST(Runtime::create(config));
    for (int i = 3; i < 7; ++i) MUST(runtime.loadModule(argv[i]));
    MUST(runtime.loadModule(argv[1]));
    CHECK(MUST(runtime.graphicsInfo()).backend == backend);
    std::vector<DrawCommand> commands(width * height);
    FrameEncoder encoder(commands.data(), unsigned(commands.size()));
    const std::uint16_t white[]{pixel(0xffffff)};
    for (unsigned frame = 0; frame < 72; ++frame) {
        encoder.begin({white, 1, 1, 1});
        // Alternate dense (more than one batch) and sparse frames. Hold
        // the layout steady for several frames, then move every boundary.
        const unsigned step = 1u << ((frame / 6) % 4);
        const auto color = [&](unsigned x, unsigned y) {
            // Change only the last tile after two otherwise identical frames.
            if (frame % 3 == 2 && x >= width - step && y >= height - step) return 0xffffffu;
            return 0xffu << (8 * ((x / step + y / step + frame / 3) % 3));
        };
        for (unsigned y = 0; y < height; y += step)
            for (unsigned x = 0; x < width; x += step) {
                if (y / step % 2) {
                    CHECK(encoder.fill(x, y, step, step, color(x, y)));
                } else {
                    CHECK(encoder.submitScreenQuad({short(x), short(y)}, {short(x + step), short(y + step)},
                                                   color(x, y), {0, 0, 1, 1}, {}));
                }
            }
        MUST(runtime.tick(.01f, encoder.frame()));
        std::span<const std::uint8_t> pixels;
        unsigned w{}, h{};
        CHECK(display.read(pixels, w, h) && w == width && h == height);
        for (unsigned y = 0; y < h; ++y)
            for (unsigned x = 0; x < w; ++x) {
                const auto* p = pixels.data() + 4 * (y * w + x);
                CHECK(((p[0] << 16) | (p[1] << 8) | p[2]) == color(x, y));
            }
    }
    // Hold the draw layout steady across frames, then replace the atlas,
    // remove its white patch and change only the panel tint.
    std::array<std::uint16_t, 4 * 3> atlas{};
    for (unsigned frame = 0; frame < 16; ++frame) {
        const unsigned sprite = (frame / 4) % 2 ? 0xff0000 : 0x00ff00;
        const unsigned panel = frame % 4 == 3 ? 0xffff00 : 0x0000ff;
        atlas.fill(pixel(frame >= 8 ? sprite : 0xffffff));
        atlas.front() = pixel(sprite);
        encoder.begin({atlas.data(), 4, 3, 2 + frame / 4});
        CHECK(encoder.submitScreenQuad({0, 0}, {32, height}, 0xffffff, {0, 0, 1, 1}, {}));
        CHECK(encoder.fill(32, 0, 64, height, panel));
        CHECK(encoder.submitScreenQuad({96, 0}, {width, height}, 0xffffff, {0, 0, 1, 1}, {}));
        MUST(runtime.tick(.01f, encoder.frame()));
        std::span<const std::uint8_t> pixels;
        unsigned w{}, h{};
        CHECK(display.read(pixels, w, h) && w == width && h == height);
        for (unsigned i = 0; i < w * h; ++i) {
            const auto* p = pixels.data() + 4 * i;
            const auto expected = i % w >= 32 && i % w < 96 ? panel : sprite;
            CHECK(unsigned((p[0] << 16) | (p[1] << 8) | p[2]) == expected);
        }
    }
    FrameProfiler timings;
    if (backend==GraphicsBackend::Vulkan) {
        // A sprite-only window needs no depth image. An explicit depth test
        // on one overlay must allocate the attachment and reject its pixels.
        // Return to plain sprites to exercise command reuse across the switch.
        Material hidden;
        MUST(hidden.setDepth(Compare::Never,false));
        for (unsigned i=0;i<8;++i) {
            const bool depth=i==1 || i==6;
            encoder.begin();
            CHECK(encoder.fill(0,0,width,height,0xff0000));
            CHECK(encoder.fill(0,0,width,height,0x00ff00,{.material=depth?&hidden:nullptr}));
            if (i<2) {
                timings.clear();
                timings.record(true);
                {
                    auto frame=timings.frame(runtime);
                    MUST(runtime.tick(.01f,encoder.frame()));
                }
                CHECK(timings.memory().hasGraphics);
                CHECK((timings.memory().graphics.targets!=0)==depth);
            } else MUST(runtime.tick(.01f,encoder.frame()));
            std::span<const std::uint8_t> pixels;
            unsigned w{},h{};
            CHECK(display.read(pixels,w,h) && w==width && h==height);
            CHECK(pixels[0]==(depth?255:0) && pixels[1]==(depth?0:255));
        }
        timings.clear();
    }
    // Interleave instance data with sprite uploads, then change both the
    // transforms and tints without changing the draw count.
    auto* left = MUST(runtime.createObject("left"));
    auto* right = MUST(runtime.createObject("right"));
    auto* a = MUST(left->addComponent(Levels::Primitive3D{.color=0xff0000}));
    auto* b = MUST(right->addComponent(Levels::Primitive3D{.color=0x00ff00}));
    for (unsigned i = 0; i < 10; ++i) {
        const float side = i & 1 ? -1.f : 1.f;
        left->transform().position = {-side, 0, 0};
        right->transform().position = {side, 0, 0};
        a->color = i % 3 ? 0xff0000 : 0xffff00;
        encoder.begin({white, 1, 1, 10});
        CHECK(encoder.fill(0, 0, width, 4, 0x0000ff));
        MUST(runtime.tick(.01f, encoder.frame()));
        std::span<const std::uint8_t> pixels;
        unsigned w{}, h{};
        CHECK(display.read(pixels, w, h) && w == width && h == height);
        auto rgb = [&](unsigned x, unsigned y) {
            const auto* p = pixels.data() + 4 * (y*w + x);
            return unsigned((p[0] << 16) | (p[1] << 8) | p[2]);
        };
        CHECK(rgb(52, 36) == (side > 0 ? a->color : b->color));
        CHECK(rgb(76, 36) == (side > 0 ? b->color : a->color));
        CHECK(rgb(63, 1) == 0x0000ff);
    }

    // Rotate the local axes and alternate single and batched draws. The
    // world-facing normal must still get light, including after an unlit frame.
    auto* source = MUST(runtime.createObject("sun"));
    auto* sun = MUST(source->addComponent(Light3D{.intensity=.8f}));
    a->color = b->color = 0xffffff;
    left->transform().position = {-1,0,0};
    right->transform().position = {1,0,0};
    left->transform().rotation = {0,90,0};
    for (unsigned i=0;i<9;++i) {
        source->setActive(i%3 != 2);
        sun->color = i%3 ? 0x0000ff : 0xff0000;
        right->setActive(i%2);
        encoder.begin({white,1,1,10});
        CHECK(encoder.fill(0,0,width,4,0x00ff00));
        MUST(runtime.tick(.01f,encoder.frame()));
        std::span<const std::uint8_t> pixels;
        unsigned w{},h{};
        CHECK(display.read(pixels,w,h) && w==width && h==height);
        for (unsigned x : {52u,76u}) {
            if (x==76 && !right->active()) continue;
            const auto* p=pixels.data()+4*(36*w+x);
            if (i%3==2) CHECK(p[0]==255 && p[1]==255 && p[2]==255);
            else if (i%3==0) CHECK(p[0]>p[2]+80 && p[0]>p[1]+80);
            else CHECK(p[2]>p[0]+80 && p[2]>p[1]+80);
        }
        CHECK(pixels[4*(w+63)+1]==255);
    }

    // Exercise the native mesh shader and the built-in film graph on an actual
    // framebuffer. Keep all objects alive while swapping quality profiles.
    using Preset = RenderQuality::Preset;
    source->setActive(true);
    sun->color = 0xff0000;
    sun->intensity = 5.f;
    left->transform() = {};
    right->setActive(false);
    auto* settings = MUST(runtime.createObject("quality"));
    auto* quality = MUST(settings->addComponent(RenderQuality{}));
    struct Sample { unsigned red{}, green{}, blue{}, total{}; };
    timings.record(true);
    auto capture = [&] {
        auto frame = timings.frame(runtime);
        encoder.begin({white,1,1,10});
        MUST(runtime.tick(.01f,encoder.frame()));
        std::span<const std::uint8_t> pixels;
        unsigned w{},h{};
        CHECK(display.read(pixels,w,h) && w==width && h==height);
        const auto center = 4*((h/2)*w+w/2);
        Sample result{pixels[center],pixels[center+1],pixels[center+2]};
        for (unsigned i=0;i<4*w*h;i+=4) result.total += pixels[i]+pixels[i+1]+pixels[i+2];
        return result;
    };
    const auto basic = capture();
    // Two simulation endpoints miss the centre. The presentation at half
    // a tick must match the original centred mesh without changing the ECS.
    struct Moving {
        GameObject* actor;
        unsigned objectCount() const { return 1; }
        GameObject* object(Runtime&, unsigned) const { return actor; }
    } moving{left};
    RenderInterpolation history;
    left->transform().position.x = -2;
    MUST(history.capture(runtime, moving));
    left->transform().position.x = 2;
    const auto endpoint = capture();
    CHECK(endpoint.red != basic.red);
    history.prepare(runtime, moving, .5f);
    runtime.draw().interpolation(&history);
    const auto halfway = capture();
    CHECK(halfway.red == basic.red && halfway.total == basic.total);
    CHECK(left->transform().position.x == 2 && !runtime.draw().interpolation());
    CHECK(capture().red == endpoint.red);
    left->transform().position.x = 0;
    *quality = RenderQuality::preset(Preset::Balanced);
    const auto lit = capture();
    CHECK(lit.red > lit.blue + 80);
    // Light the front of the cube with a green chart while a red static
    // source is present. Reading the framebuffer catches double-counted lights,
    // stale atlas descriptors and differences between GL and Vulkan bindings.
    Lighting3D offline;
    CHECK(offline.add({},Light3D{.color=0x00ff00,.intensity=2,.baked=true}));
    LightBaker3D baker(offline);
    LightmapPlane3D wall{left->id(),Transform{.position={0,0,.5f}}};
    auto* baked=MUST(settings->addComponent(MUST(baker.bake({&wall,1},{.resolution=8}))));
    sun->baked=true;
    const auto chart=capture();
    CHECK(chart.green>chart.red+80 && chart.green>chart.blue+80);
    // The lightmap belongs to the winning profile. Equal priorities prefer the lower object ID.
    auto* other=MUST(runtime.createObject("direct lighting"));
    auto* direct=MUST(other->addComponent(RenderQuality::preset(Preset::Balanced)));
    direct->priority=1;
    const auto unbaked=capture();
    CHECK(unbaked.red>unbaked.green+80);
    direct->priority=quality->priority;
    CHECK(capture().total==(settings->id()<other->id()?chart.total:unbaked.total));
    MUST(runtime.destroyObject(other->id()));
    *baked=MUST(baker.bake({},{.probes={{-1,-1,-1},{1,1,1},2,2,2}}));
    const auto probe=capture();
    CHECK(probe.green>probe.red+80 && probe.green>probe.blue+80);
    // Metals reject the diffuse term. Their green target now comes entirely
    // from the local probe in the reflected view direction.
    auto* rough=MUST(left->addComponent(Surface3D{.metallic=1,.roughness=.9f}));
    const auto ambient=capture();
    rough->reflection=0;
    CHECK(ambient.green>capture().green+50);
    MUST(left->removeComponent<Surface3D>());
    baked->intensity=0;
    sun->baked=false;
    CHECK(capture().total==lit.total);
    quality->exposure = .05f;
    const auto dim = capture();
    CHECK(dim.red + 15 < lit.red);
    *quality = RenderQuality::preset(Preset::High);
    quality->bloomStrength = 1;
    const auto glow = capture();
    quality->bloomStrength = 0;
    const auto plain = capture();
    CHECK(glow.total > plain.total + 100);
    sun->color = 0x0000ff;
    const auto blue = capture();
    CHECK(blue.blue > blue.red + 80);
    quality->saturation = 0;
    const auto gray = capture();
    CHECK(gray.red == gray.green && gray.green == gray.blue);
    quality->saturation = 1;
    quality->volumeDensity = .55f;
    const auto haze = capture();
    CHECK(haze.blue > haze.red && haze.total != blue.total);
    quality->volumeDensity = 0;
    CHECK(capture().total == blue.total);

    // A small step between two adjacent front faces must darken the recessed
    // face when SSAO is enabled, even without light-space shadows.
    right->setActive(true);
    right->transform().position = {0,0,-.2f};
    right->transform().scale = {3,3,1};
    sun->shadows = false;
    sun->intensity = .4f;
    quality->aoStrength = 0;
    const auto flat = capture();
    quality->aoStrength = 4;
    CHECK(capture().total < flat.total);
    quality->aoRadius = .001f;
    CHECK(capture().total == flat.total);

    // A foreground occluder under an angled sun casts onto the background
    // cube outside its own screen-space outline.
    *quality = RenderQuality::preset(Preset::Balanced);
    right->transform().position.z = -1.5f;
    source->transform().rotation.y = 35.f;
    const auto unshadowed = capture();
    sun->shadows = true;
    const auto shadowed = capture();
    CHECK(shadowed.total + 100 < unshadowed.total);
    // Keep both receivers outside the volume to isolate the weighted PCF
    // kernel from any indirect light. Moving no geometry preserves the result.
    *baked=MUST(baker.bake({},{.probes={{10,10,10},{11,11,11},2,2,2}}));
    const auto smooth=capture();
    CHECK(smooth.total!=shadowed.total && smooth.total+100<unshadowed.total);
    CHECK(capture().total==smooth.total);
    baked->intensity=0;
    CHECK(capture().total==shadowed.total);
    // Replace the front cube with identical geometry. Changing only UV or
    // cutoff must invalidate both the visible surface and its projected shadow.
    left->setActive(false);
    const auto background = capture();
    auto* leaf = MUST(runtime.createObject("leaf"));
    MUST(leaf->addComponent(Levels::Primitive3D{}));
    auto* surface = MUST(leaf->addComponent(Surface3D{.alphaCutoff=128}));
    auto* material = MUST(leaf->addComponent(Material{
        .texture="mask.bmp",.offsetU=.125f,.scaleU=.25f,.blend="opaque",.filter="nearest"}));
    CHECK(capture().total == background.total);
    material->offsetU = .625f;
    CHECK(capture().total == shadowed.total);
    material->offsetU = .125f;
    CHECK(capture().total == background.total);
    surface->alphaCutoff = 64;
    CHECK(capture().total == shadowed.total);
    surface->alphaCutoff = 65;
    CHECK(capture().total == background.total);
    leaf->setActive(false);
#if ALPHA_TEST_SLANG
    // Move an off-camera bind mesh into view without touching its vertices.
    // Compare both color and projected shadow with the software deformation.
    {
        auto* actor=MUST(runtime.createObject("skinned"));
        auto* geometry=MUST(actor->addComponent<Drawable>());
        auto* attributes=MUST(actor->addComponent<VertexAttributes>());
        auto* paint=MUST(actor->addComponent(Material{.texture="mask.bmp",.offsetU=.625f,.scaleU=.25f,
                                                     .blend="opaque",.filter="nearest"}));
        auto* finish=MUST(actor->addComponent(Surface3D{}));
        const ModelVertex points[]{{9.5f,-.5f,0,0,0,1},{10.5f,-.5f,0,0,0,1},
                                   {10.5f,.5f,0,0,0,1},{9.5f,.5f,0,0,0,1}};
        constexpr unsigned triangles[]{0,1,2,0,2,3};
        const Animation::Joint joints[]{{0},{1}};
        constexpr Animation::Weights weight{{0,1},{.5f,.5f}};
        const Animation::Weights weights[]{weight,weight,weight,weight};
        const Animation::Skin skin{joints,weights,points,triangles};
        Animation::Pose pose[2];
        Animation::Matrix palette[2];
        auto prepare=[&](bool gpu) {
            paint->shader=gpu?"skin.slang":"";
            paint->parameters.clear();
            CHECK(skin.prepare(2,*geometry,attributes,gpu));
        };
        auto sample=[&](float shift,bool gpu) {
            pose[0].world.origin.x=shift-10.5f;
            pose[1].world.origin.x=shift-9.5f;
            CHECK(skin.apply(pose,palette,*geometry,paint,gpu));
            return capture();
        };
        prepare(true);
        const auto center=sample(0,true);
        CHECK(center.total!=background.total && center.blue>center.red);
        CHECK(center.total==sample(0,true).total);
        sun->shadows=false;
        CHECK(center.total+100<sample(0,true).total);
        sun->shadows=true;
        finish->alphaCutoff=128;
        const auto shifted=sample(-1,true);
        CHECK(shifted.total==sample(-1,true).total);
        paint->offsetU=.125f;
        CHECK(sample(-1,true).total==background.total);
        paint->offsetU=.625f;
        CHECK(sample(-1,true).total==shifted.total);
        prepare(false);
        CHECK(sample(-1,false).total==shifted.total);
        CHECK(sample(0,false).total==center.total);
        MUST(runtime.destroyObject(actor->id()));
    }
#endif
    left->setActive(true);
    source->transform().rotation = {};

    right->setActive(false);
    // Eight lights outside the receiver, plus one local light. Move the latter
    // between cells and cross the inline/clustered boundary without reloading.
    sun->intensity=0;
    std::vector<GameObject*> extras;
    for (unsigned i=0;i<8;++i) {
        auto* lamp=MUST(runtime.createObject("local"+std::to_string(i)));
        MUST(lamp->addComponent(Light3D{.kind=Light3D::Point,.color=0x00ff00,.intensity=6,.range=4,.shadows=false}));
        lamp->transform().position={100,0,2};
        extras.push_back(lamp);
    }
    const auto dark=capture();
    extras.back()->transform().position.x=0;
    const auto local=capture();
    CHECK(local.green>dark.green+60 && local.green>local.red+60);
    left->setActive(false);
    leaf->setActive(true);
    material->offsetU = .625f;
    CHECK(capture().total == local.total);
    leaf->setActive(false);
    left->setActive(true);
    extras.front()->setActive(false);
    CHECK(capture().green==local.green);
    extras.front()->setActive(true);
    extras.back()->transform().position.x=100;
    CHECK(capture().green==dark.green);
    // Clustered lighting and masked geometry use the same chart binding.
    wall.receiver=leaf->id();
    *baked=MUST(baker.bake({&wall,1},{.resolution=8}));
    left->setActive(false);
    leaf->setActive(true);
    const auto cutout=capture();
    CHECK(cutout.green>cutout.red+80 && cutout.green>cutout.blue+80);
    MUST(settings->removeComponent<BakedLighting3D>());
    leaf->setActive(false);
    left->setActive(true);
    for (auto* lamp:extras) lamp->setActive(false);
    sun->color = 0xff0000;
    sun->intensity = 5.f;
    sun->shadows = true;
    *quality = RenderQuality::preset(Preset::Basic);
    CHECK(capture().total == basic.total);

    // A tiny horizontal cubemap has a green +Z face and black elsewhere.
    // A polished surface at the center of the screen must reflect that face.
    source->setActive(false);
    auto* mirror = MUST(left->addComponent(Surface3D{.metallic=1,.roughness=.08f}));
    *quality = {.perPixel=true,.environment="reflection.bmp"};
    const auto reflected = capture();
    CHECK(reflected.green > reflected.red + 100 && reflected.green > reflected.blue + 100);
    // A polished floor sees the bright cube above it, even without a probe.
    // The screen-space pass shares the camera depth texture with SSAO.
    right->setActive(true);
    right->transform() = {};
    MUST(right->addComponent(Surface3D{.reflection=0,.emissive=3}));
    left->transform().position = {0,-.7f,0};
    left->transform().scale = {8,.1f,6};
    *quality = {.perPixel=true,.ssao=true,.toneMap=true};
    const auto floor = capture();
    quality->screenReflections = 1;
    CHECK(capture().total > floor.total + 100);
    mirror->reflection = 0;
    CHECK(capture().total == floor.total);
    CHECK(timings.gpuUnavailable() || timings.gpuHistory().count);
    checkGpuPasses(timings, backend);
}

void checkSpriteBatches(Runtime& runtime) {
    auto create = reinterpret_cast<PFNGLGENQUERIESPROC>(SDL_GL_GetProcAddress("glGenQueries"));
    auto begin = reinterpret_cast<PFNGLBEGINQUERYPROC>(SDL_GL_GetProcAddress("glBeginQuery"));
    auto end = reinterpret_cast<PFNGLENDQUERYPROC>(SDL_GL_GetProcAddress("glEndQuery"));
    auto result = reinterpret_cast<PFNGLGETQUERYOBJECTUIVPROC>(SDL_GL_GetProcAddress("glGetQueryObjectuiv"));
    auto destroy = reinterpret_cast<PFNGLDELETEQUERIESPROC>(SDL_GL_GetProcAddress("glDeleteQueries"));
    CHECK(create && begin && end && result && destroy);
    GLuint query{};
    create(1, &query);
    constexpr unsigned sprites = 128 * 64;
    std::vector<DrawCommand> commands(sprites + 4);
    FrameEncoder encoder(commands.data(), unsigned(commands.size()));
    auto samples = [&] {
        GLuint passed{};
        begin(GL_SAMPLES_PASSED, query);
        MUST(runtime.tick(.01f, encoder.frame()));
        end(GL_SAMPLES_PASSED);
        result(query, GL_QUERY_RESULT, &passed);
        return passed;
    };
    const auto scene = samples();
    CHECK(encoder.fill(0, 0, 128, 128, 0xffffff));
    const auto reference = samples();
    CHECK(reference > scene);
    const std::uint16_t atlas[]{pixel(0xff0000), pixel(0x00ff00), pixel(0x0000ff), pixel(0xffffff)};
    encoder.begin({atlas, 2, 2, 1});
    constexpr Sprite uv{0, 0, 2, 2};
    for (short y = 0; y < 64; ++y)
        for (short x = 0; x < 128; ++x)
            CHECK(encoder.submitScreenQuad({x, y}, {short(x + 1), short(y + 1)}, 0xffffff, uv, {}));
    CHECK(encoder.submitScreenQuad({0, 64}, {32, 128}, 0xffffff, uv, {}));
    CHECK(encoder.submit({.points={{32,64},{96,64},{32,128}}, .color=0xffffff, .w=2, .h=2,
                          .mapping={{{2,0},{2,2},{0,0}}, true}}));
    CHECK(encoder.submit({.points={{96,64},{96,128},{32,128}}, .color=0xffffff, .w=2, .h=2,
                          .mapping={{{2,2},{0,2},{0,0}}, true}}));
    CHECK(encoder.fill(96, 64, 32, 64, 0xffffff));
    const auto tiled = samples();
    destroy(1, &query);
    const auto tolerance = (reference - scene) / 100;
    CHECK(tiled + tolerance >= reference && tiled <= reference + tolerance);
}

SDL_WindowID nativeWindow(std::string_view title, int expectedCount) {
    int count{};
    auto** list = SDL_GetWindows(&count);
    CHECK(list && count == expectedCount);
    SDL_WindowID result{};
    for (int i = 0; i < count; ++i)
        if (title == SDL_GetWindowTitle(list[i])) result = SDL_GetWindowID(list[i]);
    SDL_free(list);
    CHECK(result);
    return result;
}

void checkPresentation(const Window& window, std::string_view requested, bool vulkan) {
    CHECK(MUST(window.presentMode()) == requested);
    CHECK(MUST(window.vsync()) == (requested != "immediate"));
    const auto active = MUST(window.activePresentMode());
    if (vulkan) {
        CHECK(active == requested || active == "fifo" || (requested == "immediate" && active == "mailbox"));
    } else {
        CHECK(active == "fifo" || active == "immediate");
    }
    CHECK(!MUST(window.fullscreen()) && !MUST(window.isFullscreen()));
}

void checkWindows(Runtime& runtime, const char* renderer, GraphicsProfile& profile, std::uint32_t requestedSamples) {
    const auto windows = runtime.windows();
    const auto main = MUST(windows.main());
    const bool vulkan = MUST(runtime.graphicsInfo()).backend == GraphicsBackend::Vulkan;
    checkPresentation(main, "fifo", vulkan);
    CHECK(windows.count() == 1);
    CHECK_ERROR(windows.create("invalid", 0, 100));
    CHECK_ERROR(windows.create("invalid", 200, UINT32_MAX));
    CHECK_ERROR(windows.create(std::string_view("a\0b", 3), 200, 100));
    CHECK_ERROR(main.setCamera(0, 0, -1));
    CHECK_ERROR(main.setPresentMode("invalid"));
    CHECK_ERROR(main.setPresentMode(std::string_view("fifo\0", 5)));
    CHECK(MUST(main.presentMode()) == "fifo");
    const auto cancelled = MUST(windows.create("cancelled", 200, 100));
    MUST(cancelled.close());
    CHECK_ERROR(cancelled.close());
    CHECK(!cancelled.isOpen());

    WindowId ids[2]{};
    MUST(runtime.jobs().parallelFor(2, [&](std::size_t i) {
        auto window = MUST(windows.create("Duplicate", 240, 160));
        ids[i] = window.id();
        MUST(window.setCamera(10, 20, 1.f + i));
    }));
    CHECK(ids[0] != ids[1] && ids[0] != cancelled.id());
    auto overview = MUST(windows.get(ids[0]));
    auto preview = MUST(windows.get(ids[1]));
    CHECK(windows.count() == 3);
    CHECK(MUST(overview.presentMode()) == "immediate" && !MUST(preview.vsync()));
    CHECK_ERROR(overview.activePresentMode());
    CHECK_ERROR(overview.isFullscreen());
    MUST(runtime.tick(0.01f));
    nativeWindow("Duplicate", 3);
    const auto previous = MUST(overview.activePresentMode());
    MUST(runtime.jobs().parallelFor(2, [&](std::size_t i) {
        if (i == 0) MUST(overview.setPresentMode("mailbox"));
        else MUST(overview.setFullscreen(true));
    }));
    CHECK(MUST(overview.presentMode()) == "mailbox" && MUST(overview.fullscreen()));
    CHECK(MUST(overview.activePresentMode()) == previous && !MUST(overview.isFullscreen()));
    CHECK(!MUST(preview.fullscreen()) && !MUST(preview.vsync()) && MUST(main.vsync()));
    MUST(overview.setFullscreen(false));
    auto settings = MUST(runtime.currentSettings());
    CHECK(!settings.graphics.fullscreen && settings.graphics.mode() == PresentMode::Fifo);
    settings.graphics.fullscreen = true;
    settings.graphics.presentMode = "invalid";
    CHECK_ERROR(runtime.applySettings(settings));
    CHECK(!MUST(main.fullscreen()) && MUST(main.vsync()));
    settings.graphics.presentMode = "immediate";
    MUST(runtime.applySettings(settings));
    CHECK(MUST(main.fullscreen()) && !MUST(main.vsync()));
    MUST(main.setFullscreen(false));
    const auto snapshot = MUST(runtime.currentSettings()).graphics;
    CHECK(!snapshot.fullscreen && snapshot.mode() == PresentMode::Immediate && !snapshot.vsync);
    MUST(preview.setVsync(true));
#if ALPHA_TEST_GRAPH
    profile.source = "graph.json";
    profile.postProcessing = true;
    for (int i = 0; i < 3; ++i) {
        MUST(profile.setEffectParams("split", .125f, .03125f, 8.f, .5f + .25f * i));
        MUST(runtime.tick(0.01f));
    }
    const auto beforeResize = MUST(overview.presentedFrames());
#endif
    MUST(overview.setSize(300, 210));
    MUST(overview.setSize(330, 220));
    MUST(preview.setTitle("Preview"));
    MUST(main.setTitle("Primary"));
    for (int i = 0; i < 4; ++i) MUST(runtime.tick(0.01f));
    CHECK(MUST(overview.presentedFrames()) && MUST(preview.presentedFrames()));
    CHECK(MUST(overview.width()) == 330 && MUST(overview.height()) == 220);
    checkPresentation(main, "immediate", vulkan);
    checkPresentation(overview, "mailbox", vulkan);
    checkPresentation(preview, "fifo", vulkan);
    const auto samples = MUST(runtime.graphicsInfo()).activeMsaaSamples;
    CHECK(std::has_single_bit(samples) && samples <= requestedSamples);
#if ALPHA_TEST_GRAPH
    CHECK(MUST(overview.presentedFrames()) > beforeResize);
    const auto beforeSwitch = MUST(preview.presentedFrames());
    profile.source = "graphics.json";
    for (int i = 0; i < 4; ++i) MUST(runtime.tick(0.01f));
    CHECK(MUST(preview.presentedFrames()) > beforeSwitch);
#endif

    MUST(preview.setFullscreen(true));
    MUST(runtime.loadModule(renderer));
    CHECK(main.id() == MUST(windows.main()).id() && windows.count() == 3);
    CHECK(MUST(preview.fullscreen()) && !MUST(main.fullscreen()));
    CHECK_ERROR(preview.activePresentMode());
    CHECK_ERROR(preview.isFullscreen());
    MUST(preview.setFullscreen(false));
    for (int i = 0; i < 3; ++i) MUST(runtime.tick(0.01f));
    checkPresentation(main, "immediate", vulkan);
    checkPresentation(overview, "mailbox", vulkan);
    checkPresentation(preview, "fifo", vulkan);
    CHECK(MUST(preview.camera()) == Camera2D{10, 20, 2});
    CHECK(MUST(preview.presentedFrames()) && MUST(overview.presentedFrames()));
    const auto target = nativeWindow("Preview", 3);
    // Complete the asynchronous fullscreen transition before injecting focus and key events.
    CHECK(SDL_SyncWindow(SDL_GetWindowFromID(target)));
    SDL_PumpEvents();
    SDL_Event event{};
    event.type = SDL_EVENT_WINDOW_FOCUS_GAINED;
    event.window.windowID = target;
    CHECK(SDL_PushEvent(&event));
    event.key = {.type = SDL_EVENT_KEY_DOWN, .windowID = target, .scancode = SDL_SCANCODE_A, .down = true};
    CHECK(SDL_PushEvent(&event));
    MUST(runtime.tick(0.01f));
    CHECK(MUST(windows.focused()).id() == preview.id() && preview.isFocused());
    CHECK(!main.isFocused() && !main.isKeyPressed(SDL_SCANCODE_A));
    CHECK(preview.isKeyDown(SDL_SCANCODE_A) && preview.isKeyPressed(SDL_SCANCODE_A));
    event.window = {.type = SDL_EVENT_WINDOW_FOCUS_LOST, .windowID = target};
    CHECK(SDL_PushEvent(&event));
    MUST(runtime.tick(0.01f));
    CHECK(!preview.isFocused() && !preview.isKeyDown(SDL_SCANCODE_A));
    event.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
    CHECK(SDL_PushEvent(&event));
    MUST(runtime.tick(0.01f));
    CHECK(!runtime.shouldQuit() && windows.count() == 2 && !preview.isOpen());
    CHECK_ERROR(windows.get(preview.id()));
    CHECK_ERROR(preview.setTitle("gone"));
    CHECK_ERROR(preview.width());
    CHECK_ERROR(preview.setVsync(false));
    CHECK_ERROR(preview.setFullscreen(true));
    CHECK_ERROR(preview.presentMode());
    CHECK_ERROR(preview.activePresentMode());
    MUST(runtime.jobs().submit([overview] { return overview.close(); }).get());
    MUST(runtime.tick(0.01f));
    CHECK(!runtime.shouldQuit() && windows.count() == 1);
    nativeWindow("Primary", 1);
    if (vulkan) {
        // Reuse the snapshot in immediate mode, then queue an attach and
        // detach while the primary window may still be presenting.
        const auto initial = MUST(main.presentedFrames());
        for (unsigned i = 0; i < 16; ++i) {
            profile.postProcessing = (i & 1) != 0;
            MUST(runtime.tick(0.01f));
        }
        CHECK(MUST(main.presentedFrames()) > initial);
        auto auxiliary = MUST(windows.create("Handoff", 160, 120));
        for (unsigned i = 0; i < 4; ++i) MUST(runtime.tick(0.01f));
        CHECK(MUST(auxiliary.presentedFrames()) > 0);
        MUST(auxiliary.close());
        for (unsigned i = 0; i < 4; ++i) MUST(runtime.tick(0.01f));
        CHECK(windows.count() == 1 && !auxiliary.isOpen());
    }
    MUST(runtime.unloadModule("AlphaRenderer"));
    CHECK(!main.isOpen() && windows.count() == 0);
    MUST(runtime.loadModule(renderer));
    CHECK(main.id() != MUST(windows.main()).id());
    MUST(runtime.tick(0.01f));
    event.window.windowID = nativeWindow("AlphaEngine", 1);
    CHECK(SDL_PushEvent(&event));
    MUST(runtime.tick(0.01f));
    CHECK(runtime.shouldQuit());
}
}

int main(int argc, char** argv) {
    CHECK(argc == 7);
    const std::string_view mode = argv[2];
    const std::filesystem::path root = "renderer-" + std::string(mode);
    writeTexture(root, 10);
    if (mode == "sprites_gl33" || mode == "sprites_vulkan") {
        checkSpriteFrames(mode == "sprites_gl33" ? GraphicsBackend::OpenGL33 : GraphicsBackend::Vulkan, root, argv);
        return 0;
    }
    writeGraphics(root);
    constexpr auto surface = R"({"texture":"tile.bmp","filter":"nearest","scaleU":2})";
    MUST(writeDocumentFile(root / "tile.mat", surface));
    constexpr auto triangle = "v -1 -1 0\nv 1 -1 0\nv 0 1 0\nvt 0 0\nvt 1 0\nvt 0.5 1\nf 1/1 2/2 3/3\n";
    MUST(writeDocumentFile(root / "triangle.obj", triangle));
#if ALPHA_TEST_FIELDS
    const auto shader = MUST(readDocumentFile("fields.ashader"));
    MUST(writeDocumentFile(root / "fields.ashader", shader));
    MUST(writeDocumentFile(root / "large.ashader", MUST(readDocumentFile("large.ashader"))));
#if ALPHA_TEST_SLANG
    for (auto* file : {"layered.ashader", "push_constants.ashader", "push_only.ashader"})
        MUST(writeDocumentFile(root / file, MUST(readDocumentFile(file))));
#endif
    MUST(writeDocumentFile(root / "push.mat",
        R"({"shader":"push_constants.slang","parameters":{"color":[0.5,1.0,0.25],"opacity":0.8,"gain":1.0}})"));
    MUST(writeDocumentFile(root / "alpha.materials", "auto.mat\nmesh.mat\n"));
    MUST(writeDocumentFile(root / "auto.mat", R"({"shader":"fields","components":["Water","Wind"]})"));
    MUST(writeDocumentFile(root / "mesh.mat", R"({"shader":"large","texture":"tile.bmp",
        "blend":"opaque","components":["MeshRenderer","Water","Wind"]})"));
#endif
    Config config{.workers = mode == "vk10" ? 1u : 4u, .assetRoot = root, .width = 400, .height = 300,
                  .headless = mode == "headless"};
    if (mode == "vk10" || mode == "gl21" || config.headless) config.msaaSamples = 4;
    if (mode == "sync2" || mode == "gl32") config.msaaSamples = 64;
    using enum GraphicsBackend;
    if (mode == "vk10" || mode == "timeline" || mode == "sync2" || mode == "vulkan") {
        config.graphics = {Vulkan, mode == "vulkan" || mode == "timeline", mode == "vulkan" || mode == "sync2",
                           mode != "vk10"};
    } else if (mode == "gl33") config.graphics.backend = OpenGL33;
    else if (mode == "gl32") config.graphics.backend = OpenGL32;
    else if (mode == "gl30") config.graphics.backend = OpenGL30;
    else if (mode == "gl21") config.graphics.backend = OpenGL21;
    else CHECK(mode == "fallback" || config.headless);

    if (config.headless) {
        auto forced = config;
        forced.graphics.backend = PlayStation;
        auto probe = MUST(Runtime::create(forced));
        CHECK_ERROR(probe.loadModule(argv[1]));
    }

    if (mode == "fallback") {
        auto forced = config;
        forced.graphics.backend = Vulkan;
        auto probe = MUST(Runtime::create(forced));
        auto forcedResult = probe.loadModule(argv[1]);
        CHECK(!forcedResult && forcedResult.error().starts_with("AlphaRenderer: "));
        CHECK(!forcedResult.error().ends_with("Initialization failed"));
        CHECK(!MUST(probe.hasModule("AlphaRenderer")));
        CHECK(MUST(probe.graphicsInfo()).backend == None);
        CHECK(!probe.shouldQuit());
    }

    auto runtime = MUST(Runtime::create(config));
    for (int i = 3; i < argc; ++i) MUST(runtime.loadModule(argv[i]));
    CHECK(!runtime.windows().count());
    CHECK_ERROR(runtime.windows().create("unavailable", 80, 60));
    CHECK(MUST(runtime.graphicsInfo()).backend == None);
    std::vector<GameObject*> tiles;
    auto* camera = MUST(runtime.createObject("camera"));
    camera->transform().position.z = 5;
    MUST(camera->addComponent<Camera3D>());
    auto* rear = MUST(runtime.createObject("rear"));
    rear->transform().position.z = 8;
    MUST(rear->addComponent<Camera3D>());
    MUST(rear->addComponent(CameraView{2, 1}));
    for (auto* target : {"rear", "top"}) {
        auto* monitor = MUST(runtime.createObject(target));
        monitor->transform().position = {target[0] == 'r' ? 60.f : 150.f, 50, 4};
        MUST(monitor->addComponent(Alpha::Engine::Rectangle{60, 45, 255, 255, 255, 255}));
        MUST(monitor->addComponent(RenderTexture{target}));
    }
    auto* profile = MUST(camera->addComponent<GraphicsProfile>());
    auto* backdrop = MUST(runtime.createObject("backdrop"));
    MUST(backdrop->addComponent(RenderLayer{.name="backdrop"}));
    MUST(backdrop->addComponent(Drawable{.space="screen", .shape="circle", .width=280, .height=240}));
    MUST(backdrop->addComponent(Material{.r=.2f, .g=.4f}));
    backdrop->transform().position = {200, 150, 0};
    auto* excluded = MUST(runtime.createObject("excluded"));
    MUST(excluded->addComponent(RenderLayer{.name="excluded"}));
    MUST(excluded->addComponent(Drawable{.space="screen", .model={"excluded.obj"}}));
    auto* cube = MUST(runtime.createObject("cube"));
    MUST(cube->addComponent(Drawable{.space="world", .shape="cube"}));
    cube->transform().position = {0, 0, 1};
    auto* overlay = MUST(runtime.createObject("overlay"));
    overlay->transform().position = {100, 80, .5f};
    auto* polygon = MUST(overlay->addComponent(Drawable{.space="screen"}));
    const auto a = MUST(polygon->addVertex(-30, -20, 0, 0, 0));
    const auto b = MUST(polygon->addVertex(30, -20, 0, 1, 0));
    const auto c = MUST(polygon->addVertex(0, 20, 0, .5f, 1));
    MUST(polygon->addTriangle(a, b, c));
#if ALPHA_TEST_SLANG
    auto* pushed = MUST(overlay->addComponent(Material{.source="push.mat"}));
    auto* paint = MUST(cube->addComponent(Material{.shader="push_only.slang"}));
    MUST(paint->setVec4("factor", .25f, .5f, 1.f, 1.f));
#endif
    for (int i = 0; i < 6; ++i) {
        auto* object = MUST(runtime.createObject("3D"));
        MUST(object->addComponent(MeshRenderer{.model={"triangle.obj"}}));
        object->transform().position = {float(i) * .5f - 1.f, 0, -.1f * i};
        if (i == 0) MUST(object->addComponent(Material{.texture="tile.bmp", .blend="alpha"}));
#if ALPHA_TEST_FIELDS
        if (i > 1) {
            MUST(object->addComponent(Water{.strength = i * .1}));
            MUST(object->addComponent<Wind>());
#if ALPHA_TEST_SLANG
            if (i == 2) MUST(object->addComponent(Material{.texture="tile.bmp", .shader="layered.slang",
                                                          .components={"Water", "Wind"}}));
#endif
        }
#endif
    }
    for (int i = 0; i < 1024; ++i) {
        auto* object = MUST(runtime.createObject("tile"));
        MUST(object->addComponent(Alpha::Engine::Rectangle{6, 6, 255, 180, 90, 177}));
        if (i % 4 == 0) MUST(object->addComponent(Material{.source = "tile.mat"}));
        if (i % 4 == 1) MUST(object->addComponent(Material{
            .texture = "tile.bmp", .a = 0.6f, .offsetU = 1, .scaleU = -1, .blend = "additive"}));
        if (i % 4 == 2) MUST(object->addComponent(Material{.r = 0.3f, .blend = "opaque"}));
#if ALPHA_TEST_FIELDS
        if (i % 8 == 3) {
            MUST(object->addComponent<Water>());
            MUST(object->addComponent<Wind>());
        }
#endif
        object->transform().position = {float(i % 40) * 10, float(i / 40) * 10, float(i % 3)};
        tiles.push_back(object);
    }

    for (int generation = 0; generation < 3; ++generation) {
        MUST(runtime.loadModule(argv[1]));
        CHECK(MUST(runtime.hasModule("AlphaRenderer")));
        auto info = MUST(runtime.graphicsInfo());
        CHECK(info.backend == (config.headless ? None : mode == "fallback" ? OpenGL21 : config.graphics.backend));
        CHECK(std::has_single_bit(info.activeMsaaSamples) && info.activeMsaaSamples <= config.msaaSamples);
        if (config.headless) CHECK(info.activeMsaaSamples == 1);
        CHECK(info.presentedFrames == 0);
        if (!config.graphics.timelineSemaphore) CHECK(!info.timelineSemaphore);
        if (!config.graphics.synchronization2) CHECK(!info.synchronization2);
        FrameProfiler timings;
        timings.record(true);
        for (int frame = 0; frame < 16; ++frame) {
            profile->postProcessing = frame % 2 != 0;
            MUST(profile->setEffectEnabled("middle", frame % 4 == 3));
            MUST(profile->setEffectParams("fxaa", .125f, .03125f, 8.f, float(frame) / 15));
            profile->source = frame == 5 || frame == 6 ? "flat.json" : "graphics.json";
            if (generation && (frame == 12 || frame == 13)) profile->source = "views.json";
#if ALPHA_TEST_GRAPH
            if (generation && frame >= 8 && frame <= 10) profile->source = "graph.json";
#endif
            MUST(polygon->setVertex(c, float(frame), 20, 0, .5f, 1));
#if ALPHA_TEST_SLANG
            MUST(pushed->setFloat("gain", .25f + frame / 32.f));
#endif
            cube->transform().rotation.y += 5;
            if (frame == 2 || frame == 9) {
                writeTexture(root, static_cast<unsigned char>(10 * frame + generation));
                MUST(runtime.invalidateResource("tile.bmp"));
            }
            if (frame == 3 || frame == 4) {
                MUST(writeDocumentFile(root / "tile.mat", frame == 3 ? "broken" : surface));
                MUST(runtime.invalidateResource("tile.mat"));
            }
            if (frame == 10) MUST(runtime.loadModule(argv[5]));
            if (frame == 11 || frame == 12) {
                MUST(writeDocumentFile(root / "triangle.obj", frame == 11 ? "" : triangle));
                MUST(runtime.invalidateResource("triangle.obj"));
            }
            if (frame == 13) MUST(runtime.loadModule(argv[6]));
            camera->transform().rotation.y += .1f;
#if ALPHA_TEST_FIELDS
            if (frame == 5 || frame == 6) {
                MUST(writeDocumentFile(root / "fields.ashader", frame == 5 ? "truncated" : shader));
                MUST(runtime.invalidateResource("fields.ashader"));
            }
            tiles[3]->getComponent<Water>()->strength = frame / 16.;
#endif
            for (auto* tile : tiles) {
                tile->setActive(frame != 7);
                tile->transform().rotation.z += 5;
            }
            auto sample = timings.frame(runtime);
            if (frame >= 7 && frame <= 11) {
                std::uint16_t pixels[]{0, pixel(0xff8800), pixel(unsigned(frame) << 12), pixel(0x44eeff)};
                DrawCommand queue[2];
                FrameEncoder encoder(queue, 2);
                encoder.begin({pixels, 2, 2, unsigned(frame)});
                CHECK(encoder.fill(2, 2, 20, 20, 0x503366));
                CHECK(encoder.draw(Transform{.position={12,12,0}}, Sprite{0,0,2,2,8}));
                MUST(runtime.tick(.01f, encoder.frame()));
            } else MUST(runtime.tick(.01f));
        }
        CHECK(timings.history().count == 16 && timings.latest().count > 1);
        if (!config.headless) {
            const auto& usage = timings.memory();
            CHECK(usage.hasGraphics && usage.graphicsMiB.count);
            CHECK(usage.graphics.textures > 0 && usage.graphics.meshes > 0);
        }
        if (config.headless) CHECK(!timings.gpuHistory().count);
        else CHECK(timings.gpuUnavailable() || timings.gpuHistory().count > 0);
        if (timings.gpuHistory().count) CHECK(timings.gpuHistory().count < 16 && timings.gpuHistory().p95() >= 0);
        checkGpuPasses(timings, info.backend);
        if (!generation && !config.headless) {
            FrameCapture capture;
            capture.request();
            auto scope = capture.attach(runtime.draw());
            MUST(runtime.tick(.01f));
            const auto* shot = capture.snapshot();
            CHECK(shot && shot->backend == info.backend && !shot->draws.empty());
            for (const auto& draw : shot->draws) {
                if (!draw.indexedTextures()) continue;
                CHECK(info.backend == Vulkan && config.graphics.bindlessTextures);
                CHECK(!draw.textures.empty() && draw.textures.size() <= draw.instances);
                for (const auto& image : draw.textures) CHECK(image.slot != UINT32_MAX);
            }
            capture.show(shot->draws.size() / 2);
            MUST(runtime.tick(.01f));
        }
        if (!generation && mode.starts_with("gl")) {
            profile->postProcessing = false;
            checkSpriteBatches(runtime);
        }
        CHECK(!runtime.shouldQuit());
        info = MUST(runtime.graphicsInfo());
        CHECK(std::has_single_bit(info.activeMsaaSamples) && info.activeMsaaSamples <= config.msaaSamples);
        if (!config.headless) CHECK(info.presentedFrames > 0);
        if (info.backend == Vulkan) {
            CHECK(info.peakCommandBuffers >= 2);
#if ALPHA_TEST_GRAPH
            if (generation) CHECK(info.peakCommandBuffers > config.workers * 2);
#endif
            CHECK(info.peakRecordingWorkers >= 1 && info.peakRecordingWorkers <= config.workers);
        }
        std::cout << backendName(info.backend) << ", presented " << info.presentedFrames
                  << ", MSAA " << info.activeMsaaSamples << "x of " << config.msaaSamples << "x"
                  << ", GPU samples " << timings.gpuHistory().count << ", p95 " << timings.gpuHistory().p95() << " ms"
                  << ", workers " << info.peakRecordingWorkers << ", buffers " << info.peakCommandBuffers
                  << ", timeline " << info.timelineSemaphore << ", sync2 " << info.synchronization2 << '\n';
    }
    if (config.headless) {
        CHECK(!runtime.windows().count());
        CHECK_ERROR(runtime.windows().main());
        CHECK_ERROR(runtime.windows().create("unavailable", 80, 60));
    } else checkWindows(runtime, argv[1], *profile, config.msaaSamples);
    MUST(runtime.tick(0.01f));
    MUST(runtime.destroyObject(tiles.back()->id()));
    MUST(runtime.destroyObject(overlay->id()));
    MUST(runtime.unloadModule("AlphaRenderer"));
    CHECK(MUST(runtime.graphicsInfo()).backend == None);
    CHECK(runtime.shouldQuit() == !config.headless);
}
