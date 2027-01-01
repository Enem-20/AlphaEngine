#include <Alpha/Contracts/MaterialRules.hpp>
#include "Materials.hpp"
#include "MeshPbr.hpp"
#include <Alpha/Engine/Lighting3D.hpp>
#include <Alpha/Engine/detail/FieldVisitor.hpp>
#include <Alpha/Engine/detail/MaterialSampling.hpp>

#include <cmath>

namespace Alpha::Engine::Render {
namespace {

Status compose(Quad& quad, const Material& m, bool blend, bool filter) {
    const std::array tint{m.r, m.g, m.b, m.a};
    for (std::size_t i = 0; i < tint.size(); ++i) {
        if (!detail::validMaterialTint(tint[i])) return fail("Material tint must be in [0, 1]");
        quad.color[i] *= tint[i];
    }
    // A referenced material is resolved after geometry. Apply its tint to
    // the samples as well as to the fallback color. Alpha stays per draw.
    if (quad.mesh && quad.mesh->irradiance && (m.r!=1 || m.g!=1 || m.b!=1)) {
        auto& samples=*quad.mesh->irradiance;
        for (unsigned i=0;i<6;++i) {
            auto rgb=light3d::rgb(unsigned(samples[i]));
            samples[i]=float(light3d::pack(light3d::mul(rgb,Vec3{m.r,m.g,m.b})));
        }
    }
    if (auto status = detail::composeMaterialUV(quad.uv, m); !status) return status;
    if (blend && !m.blend.empty()) {
        const auto mode = detail::lowerCamelEnum<MaterialBlend>(m.blend);
        if (!mode) return fail("Unknown material blend: " + m.blend);
        quad.blend = *mode;
    }
    if (filter) {
        const auto mode = m.filter.empty() ? MaterialFilter::Linear : detail::lowerCamelEnum<MaterialFilter>(m.filter);
        if (!mode) return fail("Unknown material filter: " + m.filter);
        quad.filter = *mode;
    }
    return {};
}

Status validate(const RasterState& state, const ShaderLimits& limits) {
    if (state.wireframe && !limits.wireframe) return fail("Wireframe unavailable on this device");
    if (state.stencil != Compare::Off && !limits.stencil) return fail("Stencil unavailable on this device");
    if (state.colorMask > 15 || state.depthWrite < -1 || state.depthWrite > 1 ||
        state.depth > Compare::Off || state.stencil > Compare::Off || state.cull > CullMode::Back ||
        state.fail > StencilOp::DecrementWrap || state.depthFail > StencilOp::DecrementWrap ||
        state.pass > StencilOp::DecrementWrap) return fail("Invalid raster state");
    return {};
}

Result<const MaterialVariant*> selectVariant(std::span<const MaterialVariant> variants,
                                             bool vulkan, const ShaderLimits& limits) {
    for (const auto& variant : variants) {
        if (variant.shader.empty()) return fail("Empty variant shader");
        bool matches = true;
        for (const auto& feature : variant.features) {
            using enum MaterialRules::Feature;
            switch (MaterialRules::feature(feature)) {
                case Vulkan: matches &= vulkan; break;
                case OpenGL: matches &= !vulkan; break;
                case Compute: matches &= limits.compute; break;
                case Geometry: matches &= limits.geometry; break;
                case Tessellation: matches &= limits.tessellation; break;
                case Wireframe: matches &= limits.wireframe; break;
                case Stencil: matches &= limits.stencil; break;
                case Unknown: return fail("Unknown material feature " + feature);
            }
        }
        if (matches) return &variant;
    }
    return nullptr;
}

using Channels = std::vector<const VertexAttributes::Channel*>;

Status captureStream(const ResourceAccess& host, const Quad& quad, const VertexAttributes* source, Channels& channels,
                     ShaderPacket& packet, const ShaderPacket* previous, const ShaderLimits& limits, bool vulkan) {
    const auto& shader = *packet.program;
    if (shader.vertex.spirv.empty() && shader.geometry.spirv.empty() && shader.hull.spirv.empty()) return {};
    if (!quad.mesh || !quad.mesh->model || !*quad.mesh->model)
        return fail("Mesh stages require a Drawable or MeshRenderer");
    if (shader.attributes.empty()) return {};
    if (!source) return fail("Missing VertexAttributes component");
    const auto joints = pbr::skinJoints(shader);
    if (shader.attributes.size() + (vulkan ? 3 : 9) > limits.vertexAttributes)
        return fail("Too many vertex attributes for this device");
    const auto count = (*quad.mesh->model)->vertices.size();
    if (auto found = packet.streams.find(quad.id); found != packet.streams.end()) {
        if (found->second->data.size() / found->second->stride != count) return fail("Incompatible attribute count");
        return {};
    }
    channels.clear();
    std::uint32_t stride{};
    for (const auto& attribute : shader.attributes) {
        const auto& fields = source->channels;
        const std::string_view name = joints && !stride ? "joints" : std::string_view(attribute.name);
        const auto it = std::ranges::find(fields, name, &VertexAttributes::Channel::name);
        if (it == fields.end() || it->width != attribute.components || !it->width ||
            it->values.size() % it->width || it->values.size() / it->width != count)
            return fail("Invalid vertex attribute " + attribute.name);
        if (std::ranges::find(it + 1, fields.end(), name, &VertexAttributes::Channel::name) != fields.end())
            return fail("Ambiguous vertex attribute " + attribute.name);
        stride += it->width;
        channels.push_back(&*it);
    }
    if (stride > limits.vertexStride / sizeof(float) || count > std::vector<float>{}.max_size() / stride)
        return fail("Vertex stream exceeds the device limit");
    auto& stream = packet.streams[quad.id];
    if (previous) {
        const auto old = previous->streams.find(quad.id);
        if (old != previous->streams.end() && old->second->stride == stride && old->second->skinJoints == joints &&
            old->second->data.size() == count * stride &&
            std::ranges::equal(old->second->widths, channels, {}, std::identity{}, &VertexAttributes::Channel::width))
            stream = old->second;
    }
    auto same = [&] {
        if (!stream) return false;
        const auto* data = stream->data.data();
        for (std::size_t i = 0; i < count; ++i)
            for (auto* channel : channels)
                for (std::size_t j = 0; j < channel->width; ++j)
                    if (*data++ != channel->values[i * channel->width + j]) return false;
        return true;
    };
    if (!same()) {
        auto next = std::make_shared<VertexStream>();
        next->stride = stride;
        for (auto* channel : channels) next->widths.push_back(channel->width);
        next->data.reserve(count * stride);
        for (std::size_t i = 0; i < count; ++i)
            for (auto* channel : channels)
                for (std::size_t j = 0; j < channel->width; ++j) {
                    const auto value = channel->values[i * channel->width + j];
                    if (!std::isfinite(value)) return fail("Non-finite vertex attribute " + channel->name);
                    next->data.push_back(value);
                }
        if (joints && !pbr::validSkin(next->data, joints)) return fail("Invalid skin joints or weights");
        next->skinJoints = joints;
        if (!host.nextResourceVersion) return fail("Missing vertex stream version service");
        next->version = host.nextResourceVersion(host.context);
        stream = std::move(next);
    }
    return {};
}

}

Status Materials::apply(std::size_t worker, std::size_t index, Quad& quad, const Material& m,
                        ComponentReader reader, const VertexAttributes* attributes) {
    if (auto status = compose(quad, m, true, true); !status) return status;
    if (m.state) quad.state = *m.state;
    if (m.shader.empty() && m.variants.empty() && !m.components.empty()) return fail("Material components require a shader");
    if (m.source.empty() && m.texture.empty() && m.shader.empty() && m.variants.empty() && !m.state) return {};
    auto& bin = bins_[worker];
    auto it = bin.lower_bound(m);
    if (it == bin.end() || Less{}(m, it->first))
        it = bin.try_emplace(it, Key{{m.source}, {m.texture}, {m.shader}, m.components, m.variants});
    it->second.push_back({index, m.blend.empty(), m.filter.empty(), !m.state, reader, attributes, m.parameters});
    return {};
}

void Materials::Binding::commit(const std::shared_ptr<ShaderPacket>& packet) {
    // The reflected names are owned by the immutable program retained by previous.
    const auto* program = packet ? packet->program.get() : nullptr;
    if (program != (previous ? previous->program.get() : nullptr))
        scene = SceneUniforms(program);
    if (previous && previous.use_count() == 1 && packet && previous->program == packet->program) {
        previous->images.clear();
        previous->streams.clear();
        spare = std::move(previous);
    } else spare.reset();
    previous = packet;
}

Status Materials::Binding::refresh(const ResourceAccess& host, const Key& key, bool vulkan, ShaderLimits limits,
                                   std::span<const Bin> bins, Snapshot& snapshot,
                                    std::shared_ptr<ShaderPacket>& packet) {
    auto capture = [&](const Asset<Material>& material, bool fallback) -> Status {
        const bool inherit = key.shader.path.empty() && key.variants.empty() && material;
        const auto& variants = inherit ? material->variants : key.variants;
        auto selected = selectVariant(variants, vulkan, limits);
        if (!selected) return std::unexpected(selected.error());
        const auto* variant = *selected;
        const auto& shader = variant ? variant->shader : inherit ? material->shaderRef().path : key.shader.path;
        const auto& names = variant && !variant->components.empty() ? variant->components :
                            inherit ? material->components : key.components;
        selectedState = variant ? variant->state : std::nullopt;
        if (selectedState) {
            if (auto status = validate(*selectedState, limits); !status) return status;
        } else if (material && material->state) {
            if (auto status = validate(*material->state, limits); !status) return status;
        }
        if (shader.empty()) {
            if (!variants.empty()) return fail("No compatible material variant or fallback");
            packet.reset();
            return {};
        }
        ProgramPtr program = previous ? previous->program : nullptr;
        if (!fallback) {
            auto loaded = loadShader(host, shader, program, vulkan, limits);
            if (!loaded) return std::unexpected(std::move(loaded).error());
            program = std::move(*loaded);
        }
        if (!program) return fail("Missing previous shader");
        if (!packet || packet.use_count() != 1)
            packet = spare ? std::move(spare) : std::make_shared<ShaderPacket>();
        std::size_t count = 0;
        for (const auto& bin : bins)
            if (auto it = bin.find(key); it != bin.end()) count += it->second.size();
        if (auto status = packet->prepare(std::move(program), count); !status) return status;
        std::vector<MaterialParameter> combined;
        auto parameters = [&](std::span<const MaterialParameter> dynamic) -> std::span<const MaterialParameter> {
            if (!inherit || material->parameters.empty()) return dynamic;
            if (dynamic.empty()) return material->parameters;
            combined.assign(dynamic.begin(), dynamic.end());
            for (const auto& value : material->parameters)
                if (std::ranges::find(dynamic, value.name, &MaterialParameter::name) == dynamic.end())
                    combined.push_back(value);
            return combined;
        };
        std::vector<ComponentView> scratch;
        scratch.reserve(names.size());
        Channels channels;
        for (std::size_t w = 0; w < bins.size(); ++w) {
            const auto& bin = bins[w];
            const auto it = bin.find(key);
            if (it == bin.end()) continue;
            for (const auto& use : it->second) {
                const auto& quad = snapshot.shards[w].quads[use.index];
                if (auto streams = captureStream(host, quad, use.attributes, channels, *packet, previous.get(), limits, vulkan);
                    !streams) return fail(shader + ": " + streams.error());
                auto result = plan.capture(host, use.reader, names, *packet, scratch,
                                           fallback ? previous.get() : nullptr, parameters(use.parameters));
                if (!result) return fail(shader + ": " + result.error());
            }
        }
        return {};
    };
    auto reject = [&](std::string text) -> Status {
        if (!base && !texture && !previous) return fail(std::move(text));
        if (text != diagnostic) {
            diagnostic = std::move(text);
            host.log(host.context, diagnostic.c_str());
        }
        return capture(base, true);
    };
    const auto epoch = host.revision();
    if (epoch && checked == epoch && capabilities == limits) {
        if (auto status = capture(base, true); !status) return status;
        commit(packet);
        return {};
    }
    auto images = detail::resolveMaterialImages(host.assets, key.source.view(), key.texture.view());
    if (!images) return reject(std::move(images).error());
    if (auto status = capture(images->base, false); !status)
        return reject("Material " + (key.source.path.empty() ? key.shader.path : key.source.path) + ": " + status.error());
    capabilities = limits;
    checked = epoch;
    base = std::move(images->base);
    texture = std::move(images->texture);
    commit(packet);
    diagnostic.clear();
    return {};
}

std::size_t Materials::activate(const Key& key) {
    auto it = cache_.try_emplace(key).first;
    auto& slot = it->second.slot;
    if (slot == SIZE_MAX) {
        slot = active_.size();
        active_.push_back(&*it);
    }
    return slot;
}

Status Materials::appendOverlay(Snapshot& snapshot, std::span<const OverlayQuad> commands) {
    if (commands.empty()) return {};
    auto& quads = snapshot.shards.back().quads;
    quads.reserve(quads.size() + commands.size());
    Key atlas;
    const char* path = nullptr;
    std::size_t slot{};
    std::uint32_t rgba{};
    std::array<float, 4> tint{};
    for (const auto& item : commands) {
        if (!item.window || !(item.color & 255) || item.width <= 0 || item.height <= 0) continue;
        const auto x = item.x, y = item.y, right = x + item.width, bottom = y + item.height;
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(right) || !std::isfinite(bottom))
            return fail("Non-finite overlay bounds");
        if (item.texture && *item.texture) {
            if (!std::isfinite(item.u) || !std::isfinite(item.v) ||
                !std::isfinite(item.u + item.du) || !std::isfinite(item.v + item.dv))
                return fail("Non-finite material UV");
            if (item.texture != path) {
                path = item.texture;
                if (atlas.texture.path != path) {
                    atlas.texture.path = path;
                    slot = activate(atlas);
                }
            }
            if (overlayRuns_.empty() || overlayRuns_.back().slot != slot || overlayRuns_.back().end != quads.size())
                overlayRuns_.push_back({quads.size(), quads.size(), slot});
            ++overlayRuns_.back().end;
        }
        if (rgba != item.color) {
            rgba = item.color;
            const auto channel = [rgba](unsigned shift) { return ((rgba >> shift) & 255) / 255.f; };
            tint = {channel(24), channel(16), channel(8), channel(0)};
        }
        const auto id = quads.size();
        auto& quad = quads.emplace_back();
        quad.id = id;
        quad.xy = {x,y, right,y, right,bottom, x,bottom};
        quad.color = tint;
        quad.uv = {item.u, item.v, item.du, item.dv};
        quad.pass = UINT32_MAX;
        quad.overlayWindow = item.window;
    }
    return {};
}

bool Materials::parallelPreparation(std::size_t uses, std::size_t count, const ResourceAccess& resources) const {
    constexpr std::size_t localMaterials = 32, localDraws = 256;
    if (count < 2) return false;
    if (count > localMaterials || uses > localDraws) return true;
    const auto revision = resources.revision();
    if (!revision) return true;
    for (std::size_t i = 0; i < count; ++i)
        if (active_[i]->second.checked != revision) return true;
    return false;
}

Status Materials::resolve(const MaterialServices& services, Snapshot& snapshot, bool vulkan, ShaderLimits limits,
                          const SceneProjections* views, std::span<const ScenePass> passes) {
    const auto& host = services.resources;
    active_.clear();
    std::size_t materialUses = 0;
    for (auto& bin : bins_) {
        std::erase_if(bin, [](const auto& entry) { return entry.second.empty(); });
        for (const auto& [key, uses] : bin) {
            activate(key);
            materialUses += uses.size();
        }
    }
    const auto sceneCount = active_.size();
    overlayRuns_.clear();
    Status overlay;
    if (!services.overlay.empty()) overlay = appendOverlay(snapshot, services.overlay);
    std::erase_if(cache_, [](const auto& entry) { return entry.second.slot == SIZE_MAX; });
    for (auto* entry : active_) entry->second.slot = SIZE_MAX;
    snapshot.textures.clear();
    snapshot.textures.resize(active_.size());
    auto count = active_.size();
    if (count > sceneCount) {
        const auto epoch = host.revision();
        while (count > sceneCount && epoch && active_[count - 1]->second.checked == epoch) {
            --count;
            snapshot.textures[count] = active_[count]->second.texture;
        }
    }
    snapshot.shaders.resize(count);
    for (const auto& run : overlayRuns_) {
        auto& quads = snapshot.shards.back().quads;
        for (auto i = run.first; i < run.end; ++i) quads[i].texture = &snapshot.textures[run.slot];
    }
    if (!count) return overlay;
    auto prepare = [&](std::size_t i) noexcept -> Status {
        auto& [key, binding] = *active_[i];
        auto& packet = snapshot.shaders[i];
        if (auto result = binding.refresh(host, key, vulkan, limits, bins_, snapshot, packet); !result) return result;
        const auto& uniforms = binding.scene;
        std::size_t draw = 0;
        auto& texture = snapshot.textures[i];
        texture = binding.texture;
        if (i >= sceneCount) return {};
        for (std::size_t w = 0; w < bins_.size(); ++w) {
            const auto& bin = bins_[w];
            auto found = bin.find(key);
            if (found == bin.end()) continue;
            for (const auto& use : found->second) {
                auto& quad = snapshot.shards[w].quads[use.index];
                if (binding.base) {
                    auto result = compose(quad, *binding.base, use.inheritBlend, use.inheritFilter);
                    if (!result) return result;
                }
                if (use.inheritState && binding.base && binding.base->state) quad.state = *binding.base->state;
                if (binding.selectedState) quad.state = *binding.selectedState;
                if (auto valid = validate(quad.state, limits); !valid) return valid;
                if (texture) quad.texture = &texture;
                if (packet) {
                    auto& entry = packet->draws[draw++];
                    if (views && uniforms.active()) uniforms.apply(quad, entry, *views, passes);
                    quad.shader = &entry;
                    if (quad.mesh && !packet->streams.empty()) {
                        auto it = packet->streams.find(quad.id);
                        if (it == packet->streams.end()) return fail("Missing captured vertex stream");
                        quad.mesh->stream = it->second.get();
                        if (it->second->skinJoints && pbr::skinFits(limits, entry.words.size()))
                            entry.skin = &it->second;
                    }
                }
            }
        }
        return {};
    };
    Status result;
    if (parallelPreparation(materialUses, count, host)) result = services.jobs.parallelFor(count, prepare, 1);
    else for (std::size_t i = 0; i < count && result; ++i) result = prepare(i);
    for (auto& bin : bins_)
        for (auto& [_, uses] : bin) uses.clear();
    if (!overlay) return overlay;
    return result;
}

}
