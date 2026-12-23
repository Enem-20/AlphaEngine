#include <Alpha/Contracts/Rectangle.hpp>
#include "api/Renderer.hpp"
#include "DesktopRenderer.hpp"
#include "QuadGeometry.hpp"
#include "FrameOverlay.hpp"
#include "Materials.hpp"
#include "MaterialCatalog.hpp"
#include "GraphicsPlan.hpp"
#include "Meshes.hpp"
#include <limits>
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace {
using namespace Alpha::Engine;
using namespace Alpha::Engine::Render;

struct State {
    struct alignas(64) Selection {
        GraphicsProfile profile;
        std::uint64_t id{};
        bool accepts(std::uint64_t candidate, int priority) const noexcept {
            return !id || priority > profile.priority || (priority == profile.priority && candidate < id);
        }
    };
    const Host& host;
    std::vector<Selection> profiles;
    Snapshot scene;
    FrameOverlay overlay;
    Materials materials;
    Meshes meshes;
    MaterialCatalog catalog;
    GraphicsPlan plan;
    DesktopRenderer renderer;

    explicit State(const Host& h) : host(h), profiles(h.jobs.workerCount), scene(h.jobs.workerCount),
        materials(h.jobs.workerCount), meshes(h.jobs.workerCount), renderer(h) {}

    Status open() {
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
        auto geometry = meshes.resolve(host, scene, plan.passes());
        auto frame = overlay.append(host, scene, materials, host.frame ? plan.framePass() : UINT32_MAX);
        auto resolved = materials.resolve(host, scene, renderer.usesSpirv(), renderer.limits());
        catalog.refresh(host);
        const Selection* choice = nullptr;
        for (const auto& candidate : profiles)
            if (candidate.id && (!choice || choice->accepts(candidate.id, candidate.profile.priority)))
                choice = &candidate;
        for (auto& candidate : profiles) candidate.id = 0;
        bool rejected = false;
        for (auto& shard : scene.shards) {
            rejected |= shard.rejected;
            shard.rejected = false;
        }
        if (!geometry) return geometry;
        if (!frame) return frame;
        if (!resolved) return resolved;
        if (rejected) {
            scene.discard();
            return {};
        }
        const bool vk = renderer.usesSpirv();
        auto style = choice ? plan.style(choice->profile) : plan.style();
        auto updated = choice ? plan.refresh(host, vk, renderer.limits(), choice->profile.source)
                              : plan.refresh(host, vk, renderer.limits());
        if (!updated) return updated;
        return renderer.draw(scene, style);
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
void gather(State& state, const View* object) noexcept {
    if (state.renderer.backend() == GraphicsBackend::None) return;
    const auto* rect = object->template get<Rectangle>();
    const auto* mesh = object->template get<MeshRenderer>();
    const auto* camera = object->template get<Camera3D>();
    const auto* drawable = object->template get<Drawable>();
    if (drawable && drawable->empty()) drawable = nullptr;
    const auto* profile = object->template get<GraphicsProfile>();
    if (!rect && !mesh && !camera && !drawable && !profile) return;
    const auto& t = *object->transform;
    const auto index = state.host.jobs.workerIndex();
    if (index >= state.scene.shards.size()) {
        state.host.reportError(state.host.context, "Invalid renderer worker index");
        return;
    }
    if (camera) state.meshes.camera(index, object->id, *camera, t);
    if (profile && state.profiles[index].accepts(object->id, profile->priority)) {
        state.profiles[index].profile = *profile;
        state.profiles[index].id = object->id;
    }
    if (!mesh && !drawable && (!rect || !rect->a)) return;
    const auto* layer = object->template get<RenderLayer>();
    if (layer && !layer->visible) return;
    const std::string_view name = layer ? std::string_view(layer->name) : "default";
    auto& shard = state.scene.shards[index];
    auto& quads = shard.quads;
    auto reject = [&](const std::string& error) {
        shard.rejected = true;
        state.host.reportError(state.host.context, error.c_str());
    };
    const auto* material = object->template get<Material>();
    bool selected = material != nullptr;
    enum class Source { Sprite, Model, Drawable };
    auto submit = [&](Quad base, Source geometry) {
        const bool world = geometry == Source::Model ||
            (geometry == Source::Drawable && drawable->space == "world");
        std::uint32_t passIndex = 0;
        for (const auto& pass : state.plan.passes()) {
            const auto slot = passIndex++;
            if (!pass.matches(name, world)) continue;
            const bool overrideMaterial = !pass.material.source.empty() || !pass.material.shader.empty();
            if (!overrideMaterial && !selected) {
                auto match = state.catalog.match(object->components);
                if (!match) {
                    reject(match.error());
                    return;
                }
                material = *match;
                selected = true;
            }
            auto quad = base;
            quad.pass = slot;
            const auto* chosen = overrideMaterial ? &pass.material : material;
            if (chosen) {
                auto status = state.materials.apply(index, quads.size(), quad, *chosen, object->components,
                                                    geometry == Source::Sprite ? nullptr : object->template get<VertexAttributes>());
                if (!status) {
                    reject(status.error());
                    return;
                }
            }
            const auto item = quads.size();
            quads.push_back(quad);
            if (geometry == Source::Model) state.meshes.add(index, item, *mesh, t);
            if (geometry == Source::Drawable) {
                auto status = state.meshes.add(index, item, object->id, *drawable, t);
                if (!status) {
                    reject(status.error());
                    return;
                }
            }
        }
    };
    if (mesh)
        submit(Quad{.id = object->id, .color = {1, 1, 1, 1}, .blend = MaterialBlend::Opaque}, Source::Model);
    if (drawable)
        submit(Quad{.id = object->id, .color = {1, 1, 1, 1},
                    .blend = drawable->space == "screen" ? MaterialBlend::Alpha : MaterialBlend::Opaque},
               Source::Drawable);
    if (!rect || !rect->a) return;
    const float w = rect->width * t.scale.x * 0.5f;
    const float h = rect->height * t.scale.y * 0.5f;
    const float angle = t.rotation.z * (std::numbers::pi_v<float> / 180.f);
    if (!std::isfinite(t.position.z) || !std::isfinite(t.position.x) || !std::isfinite(t.position.y) ||
        !std::isfinite(w) || !std::isfinite(h) || !std::isfinite(angle)) return;
    const float x = t.position.x, y = t.position.y;
    const auto xy = angle == 0.f
        ? std::array{x-w, y-h, x+w, y-h, x+w, y+h, x-w, y+h}
        : quadCorners(x, y, w, h, std::cos(angle), std::sin(angle));
    Quad quad{t.position.z, object->id, xy,
        {rect->r / 255.f, rect->g / 255.f, rect->b / 255.f, rect->a / 255.f}};
    submit(quad, Source::Sprite);
}

void process(void* instance, Object* object, float) noexcept {
    gather(*static_cast<State*>(instance), object);
}

void update(void* instance, float) noexcept {
    auto& state = *static_cast<State*>(instance);
    if (auto* frame = state.host.frame; frame && frame->objectCount) {
        auto status = state.host.jobs.parallelFor(frame->objectCount, [&](std::size_t i) noexcept -> Status {
            gather(state, &frame->objects[i]);
            return {};
        });
        if (!status) {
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
