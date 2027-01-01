#pragma once
#include "ShaderCompiler.hpp"
#include <Alpha/Engine/GameFrame.hpp>
#include <Alpha/Engine/Runtime.hpp>
#include <memory>

namespace Editor::Shaders {
using Alpha::Engine::Material;

struct PreviewProgram {
    // The numeric ABI is shared with the two inspector-only Slang programs.
    static_assert(int(Op::PBR) == 12 && int(Op::Material) == 14 && int(Op::Scene) == 16 && int(Op::Screen) == 26);
    static_assert(Graph::limit == 64);

    static Result<Material> build(const Graph& g, bool plane, bool effects) {
        if (g.needsExpansion()) {
            auto flat=Subgraphs::resolve(g);
            if (!flat) return fail(flat.error());
            return build(*flat,plane,effects);
        }
        if (auto valid = g.validate(); !valid) return fail(valid.error());
        auto order = g.order(g.first(Op::Material)->id);
        if (!order) return fail(order.error());
        if (effects) {
            auto passes = g.order(g.first(Op::Screen)->id);
            if (!passes) return fail(passes.error());
            order->insert(order->end(), passes->begin(), passes->end());
        }
        const auto has = [&](Op op) {
            return std::ranges::any_of(*order, [&](int id) { return g.get(id)->op == op; });
        };
        using TextureView = Alpha::Engine::AssetRefView<Alpha::Engine::Texture>;
        const auto available = std::ranges::find_if(g.maps, [](const auto& path) { return !path.empty(); });
        const bool maps = available != g.maps.end() && has(Op::PBR);
        auto mat = Material::shaded(Alpha::Engine::ShaderRef{
            maps ? "editor/shaders/EditorGraphMaps.slang" : "editor/shaders/EditorGraph.slang"});
        mat.blend = "opaque";
        if (has(Op::Texture) && !g.texture.empty()) {
            if (auto s = mat.bindTexture("albedo", TextureView{g.texture}); !s) return fail(s.error());
        }
        auto bind = [&](Text name, Vector value) {
            return mat.setVec4(name,value[0],value[1],value[2],value[3]);
        };
        if (maps) {
            Vector flags{};
            for (unsigned i = 0; i < Graph::MapCount; ++i) {
                flags[i] = g.maps[i].empty() ? 0.f : 1.f;
                if (auto s = mat.bindTexture(Graph::samplers[i], TextureView{flags[i] ? g.maps[i] : *available}); !s)
                    return fail(s.error());
            }
            if (auto s = bind("previewMaps", flags); !s) return fail(s.error());
        }
        if (auto s = bind("previewInfo", {float(order->size()),float(plane),float(!mat.texture.empty()),float(order->back())}); !s)
            return fail(s.error());
        if (auto s = bind("previewLight", ShaderCompiler::light(g)); !s) return fail(s.error());
        Vector eye = g.eye;
        eye[3] = g.hdr ? 1.f : 0.f;
        if (auto s = bind("previewEye", eye); !s) return fail(s.error());
        if (auto s = bind("previewScale", g.scale); !s) return fail(s.error());
        if (auto s = bind("previewOrigin", g.origin); !s) return fail(s.error());
        auto& code = mat.parameters.emplace_back();
        code.name = "previewCode";
        code.kind = Alpha::Engine::MaterialParameter::Kind::Vec4;
        code.rows.resize(Graph::limit*8);
        auto out = code.rows.begin();
        for (const auto id : *order) {
            const auto& node = *g.get(id);
            *out++ = float(node.op);
            *out++ = float(node.inputs[0]);
            *out++ = float(node.inputs[1]);
            *out++ = float(node.id);
            out = std::copy(node.values.begin(),node.values.end(),out);
        }
        return mat;
    }
};

class GpuPreview {
    std::shared_ptr<Material> material_;
    std::uint64_t assets_{}, shaders_{};
    std::array<std::string, Graph::MapCount> maps_;
    std::string failure_;
public:
    bool available() const { return bool(material_); }
    const auto& failure() const { return failure_; }
    void reset() { material_.reset(); failure_.clear(); }
    bool invalidated(const auto& runtime) const {
        return runtime.assetRevision() != assets_ || runtime.spriteShaderRevision() != shaders_;
    }
    bool update(auto& runtime, const Graph& graph, bool plane, bool effects) {
        auto result = PreviewProgram::build(graph, plane, effects);
        if (!result) {
            reset();
            return false;
        }
        auto& candidate = *result;
        const bool validate = !material_ || invalidated(runtime) || candidate.shader != material_->shader ||
            candidate.texture != material_->texture || maps_ != graph.maps;
        if (validate) {
            reset();
            maps_ = graph.maps;
            if (auto s = runtime.validateSpriteShader(candidate); !s) failure_ = s.error();
            else if (!candidate.texture.empty()) {
                auto texture = candidate.textureRef().load(runtime.resources());
                if (!texture) failure_ = texture.error();
            }
            assets_ = runtime.assetRevision();
            shaders_ = runtime.spriteShaderRevision();
            if (!failure_.empty()) return false;
        }
        material_ = std::make_shared<Material>(std::move(candidate));
        return true;
    }
    Status draw(Alpha::Engine::GameFrame& frame, const auto& area) const {
        if (!frame.fill(area.x,area.y,area.w,area.h,0xffffff,{.material=material_.get()}))
            return fail("Preview exceeds the frame budget");
        frame.retain(material_);
        return {};
    }
};
}
