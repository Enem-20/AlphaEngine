#pragma once

#include "Film.hpp"
#include <Alpha/Engine/RenderQuality.hpp>

namespace Alpha::Engine::Render {

// Built-in post-processing is an ordinary render graph. A project graph owns
// its targets, pass numbers and color space and always takes priority.
class FilmPlan {
    using Style = std::shared_ptr<const FrameStyle>;
    std::array<ProgramPtr, std::size_t(FilmStage::Count)> programs_;
    std::shared_ptr<ShaderPacket> depth_;
    RenderQuality last_{};
    Style source_, result_;
    float focal_{};
    static constexpr unsigned depthPass = UINT32_MAX-1;

    const ProgramPtr& program(const Host& host, FilmStage stage) {
        auto& result = programs_[std::size_t(stage)];
        if (!result) result = filmProgram(stage, host.nextResourceVersion(host.context));
        return result;
    }

    void depth(const Host& host, Snapshot& scene) {
        if (!depth_) {
            depth_ = std::make_shared<ShaderPacket>();
            depth_->program = program(host, FilmStage::Depth);
            depth_->draws.push_back({depth_->program.get()});
        }
        scene.shaders.push_back(depth_);
        for (auto& shard : scene.shards) {
            auto& items = shard.quads;
            const auto count = items.size();
            for (std::size_t i=0; i<count; ++i) {
                const auto& source = items[i];
                if (!source.world() || source.overlayWindow || source.blend != MaterialBlend::Opaque ||
                    source.mesh->stream || source.state.depthWrite == 0 || source.state.depth == Compare::Off ||
                    (source.shader && !source.shader->program->vertex.spirv.empty())) continue;
                auto copy = source;
                copy.pass = depthPass;
                copy.shader = depth_->draws.data();
                copy.texture = nullptr;
                copy.state = {};
                copy.state.cull = source.state.cull;
                copy.state.clockwise = source.state.clockwise;
                items.push_back(copy);
            }
        }
    }

    Style make(const Host& host, const RenderQuality& q, const FrameStyle& base, float focal) {
        auto graph = std::make_shared<RenderGraph>();
        graph->hdr = q.hdr();
        auto& nodes = graph->nodes;
        nodes.push_back({.kind=GraphKind::Scene,.name="World",.target="Scene",.passCount=depthPass});
        unsigned current = 0;
        auto effect = [&](std::string name, FilmStage stage, std::vector<unsigned> inputs,
                          std::array<float,4> params, double scale=1.) {
            nodes.push_back({.kind=GraphKind::Fullscreen,.name=name,.target=name,
                             .inputs=std::move(inputs),.program=program(host,stage),
                             .params=params,.extent={.scale=scale}});
            return unsigned(nodes.size()-1);
        };
        if (q.cameraDepth()) {
            nodes.push_back({.kind=GraphKind::Depth,.name="Camera depth",.target="Depth",
                             .firstPass=depthPass,.passCount=1});
            if (q.ssao)
                current = effect("SSAO", FilmStage::Ambient, {current,1}, {q.aoStrength,focal,q.aoRadius,q.aoBias});
            if (q.screenReflections > 0)
                current = effect("Screen reflections", FilmStage::Reflect, {current,1}, {q.reflectionDistance,focal});
        }
        if (q.bloom) {
            auto x = effect("Bloom X",FilmStage::Threshold,{current},{2,0,q.bloomThreshold},.5);
            auto y = effect("Bloom Y",FilmStage::Blur,{x},{0,1},.5);
            current = effect("Bloom and tone mapping", FilmStage::Combine, {current,y},
                             {q.exposure,q.bloomStrength});
        } else if (q.hdr()) {
            current = effect("Tone mapping",FilmStage::Resolve,{current},{q.exposure});
        }
        if (q.grade())
            current = effect("Color grading", FilmStage::Grade, {current}, {q.contrast,q.saturation,q.vignette});
        for (const auto& e : base.effects) {
            nodes.push_back({.kind=GraphKind::Fullscreen,.name=e.name,.target=e.name,
                             .inputs={current},.program=e.program,.params=e.params});
            current = unsigned(nodes.size()-1);
        }
        nodes.back().target = "screen";
        for (unsigned i=0; i+1<nodes.size(); ++i) nodes[i].slot = graph->slots++;
        auto style = std::make_shared<FrameStyle>();
        style->background = base.background;
        style->graph = std::move(graph);
        return style;
    }

public:
    Style compose(const Host& host, Snapshot& scene, const Style& base, const RenderQuality& q, float focal) {
        if ((base && base->graph) || (!q.hdr() && !q.ssao && !q.grade()) || scene.meshes.empty()) {
            result_.reset();
            source_.reset();
            return base;
        }
        if (q.cameraDepth()) depth(host,scene);
        if (!result_ || source_!=base || last_!=q || (q.cameraDepth() && focal!=focal_)) {
            static const FrameStyle defaults{};
            result_ = make(host,q,base ? *base : defaults,focal);
            last_=q;
            source_=base;
            focal_=focal;
        }
        return result_;
    }
};
}
