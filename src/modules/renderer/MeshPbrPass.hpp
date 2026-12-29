#pragma once

#include "MeshBounds.hpp"
#include "MeshLightGrid.hpp"
#include "MeshLightSet.hpp"
#include <cstring>

namespace Alpha::Engine::Render::pbr {

class Programs {
    ProgramPtr inline_,clustered_;
    Asset<Texture> white_;
public:
    Result<ProgramPtr> get(const Host& host,bool clustered) {
        auto& program=clustered?clustered_:inline_;
        if (program) return program;
        auto version=[&]{return host.nextResourceVersion?host.nextResourceVersion(host.context):0;};
        if (!white_) {
            static constexpr std::uint8_t pixels[]{255,255,255,255};
            static constexpr Texture texture{1,1,pixels};
            const auto id=version();
            if (!id) return fail("Missing fallback texture version");
            auto asset=Asset<Texture>::take({Texture::assetType,sizeof(Texture),alignof(Texture),&texture,id});
            if (!asset) return std::unexpected(asset.error());
            white_=std::move(*asset);
        }
        const auto id=version();
        if (!id) return fail("Missing per-pixel lighting program version");
        program=makeProgram(id,clustered);
        return program;
    }
    const Asset<Texture>& fallback() const { return white_; }
};

// Per-camera transient data. Only immutable snapshots and storage capacity survive a frame.
class Pass {
    struct Receiver { Quad* quad; Transform pose; Surface3D surface; };
    std::vector<Receiver> receivers_;
    std::vector<Caster> casters_;
    ShadowAtlas atlas_;
    LightVolume volume_;
    LightGrid grid_;
    LightSet lighting_;
    std::shared_ptr<ShaderPacket> storage_;
    float maxDistance_{};
    Vec3 eye_{};

public:
    void clear() {
        receivers_.clear();
        casters_.clear();
        maxDistance_=0;
        volume_={};
    }
    bool empty() const { return receivers_.empty(); }

    void record(Quad& quad,const Transform& pose,const MeshBounds& bounds,
                Vec3 eye,const Surface3D& surface) {
        using namespace light3d;
        eye_=eye;
        const auto center=add(pose.position,axes(pose.rotation).world(mul(bounds.center(),pose.scale)));
        const auto half=mul(bounds.half(),pose.scale);
        const auto offset=sub(center,eye);
        const auto radius=std::sqrt(dot(half,half));
        maxDistance_=std::max(maxDistance_,std::sqrt(dot(offset,offset))+radius);
        if (surface.castShadows)
            casters_.push_back({pose,quad.mesh->model,center,radius,quad.id});
        if (!quad.shader && std::isfinite(quad.mesh->minimumAspect)) {
            volume_.include(center,radius);
            receivers_.push_back({&quad,pose,surface});
        }
    }
    [[nodiscard]] Status publish(const Host& host,const RenderQuality& quality,
            const Environment& environment,const auto& sources,unsigned mask,
            Programs& programs,Snapshot& scene) {
        if (receivers_.empty()) return {};
        auto& lighting=lighting_;
        lighting.reset();
        if (!std::isfinite(maxDistance_)) return fail("Invalid 3D volume for shadow mapping");
        // Quantize the extent to avoid rebuilding static maps for sub-pixel camera motion.
        const float radius=std::max(2.f,std::ceil(maxDistance_*1.1f));
        for (const auto* lamp:sources.lamps) if (lamp->mask&mask) {
            auto status=lighting.add(lamp->pose,lamp->value,quality,eye_,radius,!casters_.empty());
            if (!status) return status;
        }
        for (const auto* probe:sources.probes) if (probe->mask&mask) {
            if (auto status=lighting.add(probe->pose,probe->value); !status) return status;
        }
        if (!lighting.maps().empty() && !std::ranges::is_sorted(casters_,{},&Caster::order))
            std::ranges::sort(casters_,{},&Caster::order);
        const auto grid=ShadowGrid::layout(unsigned(lighting.maps().size()),quality.shadowSize);
        lighting.layout(grid,environment,quality.hdr());
        auto depth=atlas_.prepare(host,grid,lighting.maps(),casters_);
        if (!depth) return std::unexpected(depth.error());
        const auto clustered=lighting.clustered();
        auto shader=programs.get(host,!clustered.empty());
        if (!shader) return std::unexpected(shader.error());
        const auto& program=*shader;

        // Reuse draw buffers once the previous snapshot has been released.
        // Captured frames may retain a packet beyond the next frame.
        if (storage_.use_count()!=1) storage_=std::make_shared<ShaderPacket>();
        auto& packet=storage_;
        packet->draws.clear();
        const auto count=receivers_.size();
        packet->program=program;
        packet->words.resize(words*count);
        packet->draws.reserve(count);
        auto& shadow=packet->images["depthAtlas"];
        shadow=programs.fallback();
        packet->shadows=std::move(*depth);
        auto& cube=packet->images["skyCube"];
        cube=environment.texture?environment.texture:shadow;
        packet->textures={&shadow,&cube};
        if (!clustered.empty()) {
            // Rays travel through cells between the eye and the receivers.
            if (quality.volumeDensity > 0) volume_.include(eye_, 0);
            auto table=grid_.prepare(host,volume_,clustered,lighting.data.lights[0]);
            if (!table) return std::unexpected(table.error());
            auto& image=packet->images["lightGrid"];
            image=std::move(*table);
            packet->textures.push_back(&image);
        } else {
            packet->images.erase("lightGrid");
            grid_={};
        }
        std::size_t offset{};
        for (auto& receiver:receivers_) {
            objectData(lighting.data,receiver.pose,receiver.surface,eye_);
            // The six baked irradiance rows only use RGB. Keep the same
            // fixed 240-word shader block on both desktop backends.
            lighting.data.baked[0][3]=quality.volumeDensity;
            lighting.data.baked[1][3]=quality.volumeAnisotropy;
            lighting.data.baked[2][3]=quality.volumeDistance;
            lighting.data.baked[3][3]=receiver.quad->blend == MaterialBlend::Opaque ? quality.screenReflections : 0.f;
            auto block=std::span(packet->words).subspan(offset,words);
            std::memcpy(block.data(),&lighting.data,sizeof(Parameters));
            offset+=words;
            auto& draw=packet->draws.emplace_back(ShaderDraw{program.get(),block,packet->textures,packet->shadows.get()});
            receiver.quad->shader=&draw;
        }
        scene.shaders.push_back(packet);
        return {};
    }
};
}
