#include <Alpha/Contracts/Rectangle.hpp>
#include <Alpha/Engine/Authoring/DebugStream.hpp>
#include "SceneDraws.hpp"
#include "api/Renderer.hpp"
#include "DesktopRenderer.hpp"
#include "FrameOverlay.hpp"
#include "FilmPlan.hpp"
#include "FrameSubmission.hpp"
#include "Materials.hpp"
#include "MaterialCatalog.hpp"
#include "GraphicsPlan.hpp"
#include "Meshes.hpp"
#include "SplitPlan.hpp"
#include <limits>
#include <algorithm>
#include <array>
#include <cmath>
#include <concepts>
#include <numbers>

namespace {
using namespace Alpha::Engine;
using namespace Alpha::Engine::Render;

template<class T>
concept RenderProfile = std::assignable_from<T&, const T&> && requires(const T& profile) {
    { profile.priority } -> std::convertible_to<int>;
};

struct State {
    template<RenderProfile Profile> struct Selection {
        Profile profile;
        std::uint64_t id{};
        bool accepts(std::uint64_t candidate, int priority) const noexcept {
            return !id || priority > profile.priority || (priority == profile.priority && candidate < id);
        }
        bool choose(std::uint64_t candidate, const Profile* value) {
            if (!value || !accepts(candidate, value->priority)) return false;
            profile = *value;
            id = candidate;
            return true;
        }
        void select(const Selection*& winner) const noexcept {
            if (id && (!winner || winner->accepts(id, profile.priority))) winner = this;
        }
    };
    const Host& host;
    struct alignas(64) Options {
        Selection<GraphicsProfile> style;
        Selection<RenderQuality> quality;
        BakedLighting3D baked;
    };
    std::vector<Options> profiles;
    FilmPlan film;
    Snapshot scene;
    std::unique_ptr<FrameSubmission> submission;
    FrameOverlay overlay;
    Materials materials;
    Meshes meshes;
    MaterialCatalog catalog;
    GraphicsPlan plan;
    std::unique_ptr<SplitPlan> split;
    std::unique_ptr<Authoring::DebugStream> stream;
    DesktopRenderer renderer;

    explicit State(const Host& h) : host(h), profiles(h.jobs.workerCount), scene(h.jobs.workerCount),
        materials(h.jobs.workerCount), meshes(h.jobs.workerCount), renderer(h) {}

    Status open() {
        if (auto location = Authoring::DebugStream::location(); !location.empty()) {
            stream = std::make_unique<Authoring::DebugStream>();
            if (auto status = stream->connect(location); !status) return status;
            renderer.embed(stream.get(), [](void* data, const std::uint8_t* pixels, unsigned w, unsigned h, bool flip) {
                static_cast<Authoring::DebugStream*>(data)->write(pixels, w, h, flip);
            });
        }
        if (auto status = renderer.open(); !status) return status;
        if (renderer.backend() == GraphicsBackend::None) return {};
        catalog.refresh(host);
        return plan.refresh(host, renderer.usesSpirv(), renderer.limits());
    }

    Status validateSpriteShader(const Material& material) {
        if (renderer.backend() == GraphicsBackend::None) return fail("No active renderer");
        const ResourceAccess resources(host);
        auto program = loadShader(resources, material.shader, {}, renderer.usesSpirv(), renderer.limits());
        if (!program) return fail(program.error());
        if (!(*program)->vertex.spirv.empty() || !(*program)->geometry.spirv.empty() ||
            !(*program)->hull.spirv.empty())
            return fail("Sprite shaders must use the default vertex stage");
        ShaderPacket packet;
        if (auto status = packet.prepare(std::move(*program), 1); !status) return status;
        ShaderPlan bindings;
        std::vector<ComponentView> scratch;
        return bindings.capture(resources, {}, material.components, packet, scratch, nullptr, material.parameters);
    }

    Status draw() {
        if (renderer.backend() == GraphicsBackend::None) return {};
        const Selection<GraphicsProfile>* choice = nullptr;
        const Selection<RenderQuality>* quality = nullptr;
        for (const auto& options : profiles) {
            options.style.select(choice);
            options.quality.select(quality);
        }
        auto style = choice ? plan.style(choice->profile) : plan.style();
        auto passes = plan.passes();
        const auto* views = SplitPlan::select(host.frame, scene);
        if (views) {
            if (!split) split = std::make_unique<SplitPlan>();
            passes = split->begin(*views, style, passes, scene, meshes, materials);
        } else split.reset();
        const auto& caps = renderer.limits();
        RenderQuality q;
        const bool invalid = quality && !quality->profile.valid();
        if (quality && !invalid) {
            q = quality->profile;
            const bool modern = renderer.backend() == GraphicsBackend::OpenGL33 || renderer.usesSpirv();
            if (!modern || caps.words < pbr::words || caps.samplers < 3) {
                q.perPixel = false;
                q.shadowSize = 0;
                q.environment.clear();
                q.volumeDensity = q.screenReflections = 0;
            }
            if (!modern || (style && style->graph) || (choice && !choice->profile.postProcessing)) {
                q.bloom = q.ssao = q.toneMap = false;
                q.screenReflections = q.vignette = 0;
                q.saturation = q.contrast = 1;
            }
        }
        BakedLighting3D* baked = nullptr;
        for (auto& options : profiles) {
            options.style.id = options.quality.id = 0;
            if (&options.quality == quality && !invalid && options.baked.field &&
                options.baked.intensity && caps.samplers >= 4)
                baked = &options.baked;
            else options.baked.field.reset();
        }
        auto geometry = meshes.begin(host, scene, passes, q,
                                     style && style->graph ? GpuVisibility::Off : caps.gpuVisibility);
        auto* capture = host.frame ? host.frame->capture : nullptr;
        // Profiling must not freeze or replay the frame debugger's draw list.
        const auto* costs = capture ? capture->world() : nullptr;
        if (costs) capture = nullptr;
        // FrameOverlay uses draw offsets as IDs. Never charge these to scene objects.
        const auto lastSceneCount = costs ? scene.shards.back().quads.size() : 0;
        if (host.frame && (host.frame->pageCount || host.frame->atlas.width)) renderer.reclaimAtlases();
        auto frame = overlay.append(host, scene, materials, host.frame && !views ? plan.framePass() : UINT32_MAX, passes);
        if (views && geometry && frame) split->present(*views, scene, host);
        const auto beforeOverlay = capture ? scene.shards.back().quads.size() : 0;
        auto resolved = materials.resolve(host, scene, renderer.usesSpirv(), caps,
                                          &meshes.projections(), passes);
        catalog.refresh(host);
        bool rejected = false;
        for (auto& shard : scene.shards) {
            rejected |= shard.rejected;
            shard.rejected = false;
        }
        auto shading = meshes.finish(host, scene, q, geometry && frame && resolved && !rejected && !invalid,baked);
        if (baked) baked->field.reset();
        if (invalid) return fail("Invalid RenderQuality");
        if (!geometry) return geometry;
        if (!shading) return shading;
        if (!frame) return frame;
        if (!resolved) return resolved;
        if (rejected) {
            scene.discard();
            return {};
        }
        const auto overlays = capture ? scene.shards.back().quads.size() - beforeOverlay : 0;
        if (costs) {
            for (const auto& shard : scene.shards) {
                auto rows = std::span{shard.quads};
                if (&shard == &scene.shards.back()) rows = rows.first(std::min(lastSceneCount, rows.size()));
                for (const auto& q : rows) {
                    if (!q.id || !meshes.visible(q)) continue;
                    const auto count = q.mesh ? unsigned((*q.mesh->model)->indices.size() / 3) : q.triangle ? 1u : 2u;
                    costs->report({q.id, 0, count, q.mesh ? 0 : -1});
                }
            }
        }
        meshes.filter(scene);
        const bool vk = renderer.usesSpirv();
        style = film.compose(host,scene,style,q,meshes.projections().camera(0).focal);
        if (capture) {
            if (!submission || capture->pending()) submission = std::make_unique<FrameSubmission>();
            submission->submit(*capture, scene, style, overlays, passes, renderer.backend(), materials,
                               renderer.limits().indexedTextures);
        } else if (submission) submission.reset();
        auto updated = choice ? plan.refresh(host, vk, renderer.limits(), choice->profile.source)
                              : plan.refresh(host, vk, renderer.limits());
        if (!updated) return updated;
        auto status = renderer.draw(scene, style);
        scene.recording.reset();
        return status;
    }
};

void* create(const Host* host) noexcept {
    auto state = std::make_unique<State>(*host);
    if (auto result = state->open(); !result) {
        host->reportError(host->context, result.error().c_str());
        return nullptr;
    }
    return state.release();
}

template<class View>
void gather(State& state, const View* object, std::size_t index) noexcept {
    if (state.renderer.backend() == GraphicsBackend::None) return;
    const DrawSources sources(*object);
    const auto* camera = object->template get<Camera3D>();
    const auto* profile = object->template get<GraphicsProfile>();

    const auto& t = *object->transform;
    if (index >= state.scene.shards.size()) {
        state.host.reportError(state.host.context, "Invalid renderer worker index");
        return;
    }
    state.meshes.lighting(index,*object,sources.mesh || sources.primitive ||
        (sources.drawable && sources.drawable->space=="world"));
    if (camera) {
        const auto* view = object->template get<CameraView>();
        state.meshes.camera(index, object->id, *camera, t, view ? *view : CameraView{});
    }
    auto& options = state.profiles[index];
    options.style.choose(object->id, profile);
    const auto reader = object->components;
    if (reader.find && reader.count && (reader.count > 1 || !sources)) {
        auto option = reader.find(reader.context, RenderQuality::type);
        if (options.quality.choose(object->id, static_cast<const RenderQuality*>(option.instance))) {
            auto view=reader.find(reader.context,BakedLighting3D::type);
            options.baked=view.instance?*static_cast<const BakedLighting3D*>(view.instance):BakedLighting3D{};
        }
    }
    if (!sources) return;
    auto& shard = state.scene.shards[index];
    SceneDraws draws{index, shard.quads, state.plan.passes(), state.catalog, state.materials, state.meshes};
    if (auto status = draws.gather(object, sources); !status) {
        shard.rejected = true;
        state.host.reportError(state.host.context, status.error().c_str());
    }
}

void process(void* instance, Object* object, float) noexcept {
    auto& state = *static_cast<State*>(instance);
    gather(state, object, state.host.jobs.workerIndex());
}

Status collectFrame(State& state, const RenderFrame& frame) {
    const auto* trace = FrameCapture::world(&frame);
    auto visit = [&](std::size_t i, std::size_t shard) noexcept {
        const auto& object = frame.objects[i];
        auto collect = [&] { gather(state, &object, shard); };
        if (trace) trace->measure(object.id, collect);
        else collect();
    };
    // The object processors have joined before the presentation phase.
    // A short frame can use the first shard without waking the worker pool.
    constexpr std::size_t inlineLimit = 16;
    if (frame.objectCount <= inlineLimit) {
        for (std::size_t i = 0; i < frame.objectCount; ++i) visit(i, 0);
        return {};
    }
    return state.host.jobs.parallelFor(frame.objectCount, [&](std::size_t i) noexcept -> Status {
        visit(i, state.host.jobs.workerIndex());
        return {};
    });
}

void update(void* instance, float) noexcept {
    auto& state = *static_cast<State*>(instance);
    if (auto* frame = state.host.frame; frame && frame->objectCount) {
        if (auto status = collectFrame(state, *frame); !status) {
            state.scene.discard();
            state.host.reportError(state.host.context, status.error().c_str());
            return;
        }
    }
    if (auto result = state.draw(); !result) {
        state.scene.discard();
        state.host.reportError(state.host.context, result.error().c_str());
    }
}

GraphicsInfo info(void* instance) noexcept {
    return static_cast<State*>(instance)->renderer.info();
}

}

bool Input::isKeyDown(const NativeContext& context, Key key) noexcept {
    const auto& state = *static_cast<const State*>(context.state);
    const auto i = static_cast<std::size_t>(key);
    return state.renderer.key(i, false);
}

bool Input::isKeyPressed(const NativeContext& context, Key key) noexcept {
    const auto& state = *static_cast<const State*>(context.state);
    const auto i = static_cast<std::size_t>(key);
    return state.renderer.key(i, true);
}

std::string_view Renderer::backend(const NativeContext& context) noexcept {
    return backendName(static_cast<const State*>(context.state)->renderer.backend());
}

std::uint64_t Renderer::presentedFrames(const NativeContext& context) noexcept {
    return info(context.state).presentedFrames;
}

std::uint32_t Renderer::activeMsaaSamples(const NativeContext& context) noexcept {
    return info(context.state).activeMsaaSamples;
}

std::uint64_t Renderer::maxMaterialBytes(const NativeContext& context) noexcept {
    const auto& state = *static_cast<const State*>(context.state);
    return state.renderer.backend() == GraphicsBackend::None ? 0 : state.renderer.limits().words * sizeof(float);
}

std::uint64_t Renderer::maxMaterialTextures(const NativeContext& context) noexcept {
    const auto& state = *static_cast<const State*>(context.state);
    return state.renderer.backend() == GraphicsBackend::None ? 0 : state.renderer.limits().samplers + 1;
}

std::uint32_t Renderer::maxIndexedTextures(const NativeContext& context) noexcept {
    const auto& state = *static_cast<const State*>(context.state);
    return state.renderer.backend() == GraphicsBackend::Vulkan ? state.renderer.limits().indexedTextures : 0;
}

ALPHA_MODULE const Alpha::Engine::Module* alphaModule() noexcept {
    static constexpr Alpha::Engine::SpriteShaderProvider spriteShaders{
        .validate = [](void* instance, const Material& material) noexcept {
            return static_cast<State*>(instance)->validateSpriteShader(material);
        },
    };
    static constexpr Alpha::Engine::PresentationFeatures features{
        .multipleWindows = true, .programmableShaders = true, .nativeGeometry = true
    };
    static constexpr Alpha::Engine::WindowProvider windows{
        .suspend = [](void* instance) noexcept {
            return static_cast<State*>(instance)->renderer.suspend();
        },
        .resume = [](void* instance) noexcept {
            return static_cast<State*>(instance)->renderer.resume();
        },
    };
    static const Alpha::Engine::Module api{
        .name = "AlphaRenderer",
        .create = create,
        .destroy = [](void* state) noexcept { delete static_cast<State*>(state); },
        .phase = Alpha::Engine::Phase::MainThread,
        .update = update,
        .process = process,
        .graphicsInfo = info,
        .services = Alpha::Engine::exportServices<windows, features, spriteShaders>,
        .engineConcurrency = Alpha::Engine::NativeConcurrency::Concurrent,
    };
    return &api;
}
