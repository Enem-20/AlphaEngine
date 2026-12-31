#pragma once

#include "MeshBounds.hpp"
#include "MeshLightGrid.hpp"
#include "MeshBaked.hpp"
#include <concepts>
#include <cstring>
#include <utility>

namespace Alpha::Engine::Render::pbr {

class Programs {
    ProgramPtr variants_[2][2][2];
    std::map<unsigned,ProgramPtr> skins_;
    Asset<Texture> white_;
public:
    Result<ProgramPtr> get(const auto& nextVersion,bool clustered,bool cutout=false,bool baked=false,unsigned joints=0) {
        if (joints>256) return fail("Too many skin joints");
        auto& program=joints ? skins_[8*joints+4*clustered+2*cutout+baked] : variants_[clustered][cutout][baked];
        if (program) return program;
        if (!white_) {
            static constexpr std::uint8_t pixels[]{255,255,255,255};
            static constexpr Texture texture{1,1,pixels};
            const auto id=nextVersion();
            if (!id) return fail("Missing fallback texture version");
            auto asset=Asset<Texture>::take({Texture::assetType,sizeof(Texture),alignof(Texture),&texture,id});
            if (!asset) return std::unexpected(asset.error());
            white_=std::move(*asset);
        }
        const auto id=nextVersion();
        if (!id) return fail("Missing per-pixel lighting program version");
        program=makeProgram(id,clustered,cutout,baked,joints);
        return program;
    }
    const Asset<Texture>& fallback() const { return white_; }
};

// A convex blend of joint positions stays inside the union's bounding box.
// Transforming the rest box per joint avoids a readback or a second deformation
// of every vertex. The margin includes the importer's weight-sum tolerance.
inline bool skinBounds(std::span<const std::uint32_t> palette,Vec3& center,Vec3& half) {
    if (palette.empty() || palette.size()%12 || palette.size()>12*256) return false;
    float low[3]{},high[3]{};
    for (unsigned i=0;i<palette.size();i+=4) {
        Row r;
        std::memcpy(r.data(),palette.data()+i,sizeof(r));
        const float p=r[0]*center.x+r[1]*center.y+r[2]*center.z+r[3];
        const float h=std::abs(r[0])*half.x+std::abs(r[1])*half.y+std::abs(r[2])*half.z;
        if (!std::isfinite(p) || !std::isfinite(h)) return false;
        const unsigned j=i/4%3;
        low[j]=i<12?p-h:std::min(low[j],p-h);
        high[j]=i<12?p+h:std::max(high[j],p+h);
    }
    center={(high[0]+low[0])*.5f,(high[1]+low[1])*.5f,(high[2]+low[2])*.5f};
    auto extent=[&](unsigned i) {
        return (high[i]-low[i])*.5f+.00011f*std::max(std::abs(high[i]),std::abs(low[i]));
    };
    half={extent(0),extent(1),extent(2)};
    return light3d::finite(center) && light3d::finite(half);
}

// Per-camera transient data. Only immutable snapshots and storage capacity survive a frame.
class Pass {
    struct Receiver { Quad* quad; Transform pose; Surface3D surface; };
    struct Packet { ShaderPacket shader; ProgramPtr cutout; std::vector<ProgramPtr> skins; };
    std::vector<Receiver> receivers_;
    std::vector<Caster> casters_;
    ShadowAtlas atlas_;
    LightVolume volume_;
    LightGrid grid_;
    LightSet lighting_;
    std::shared_ptr<Packet> storage_;
    bool hasCutouts_{}, unbaked_{};
    float maxDistance_{};
    std::size_t paletteWords_{};
    Vec3 eye_{};

public:
    void clear() {
        receivers_.clear();
        casters_.clear();
        maxDistance_=0;
        paletteWords_=0;
        volume_={};
        hasCutouts_=unbaked_=false;
    }
    bool empty() const { return receivers_.empty(); }

    void record(Quad& quad,const Transform& pose,const MeshBounds& bounds,
                Vec3 eye,const Surface3D& surface) {
        using namespace light3d;
        eye_=eye;
        const auto* skin=quad.shader && quad.shader->skin?quad.shader:nullptr;
        auto local=bounds.center(),extent=bounds.half();
        if (skin) {
            if (!*skin->skin || skin->words.size()!=12*(*skin->skin)->skinJoints ||
                !skinBounds(skin->words,local,extent)) {
                maxDistance_=std::numeric_limits<float>::infinity();
                return;
            }
            paletteWords_+=skin->words.size();
        }
        const auto center=add(pose.position,axes(pose.rotation).world(mul(local,pose.scale)));
        const auto half=mul(extent,pose.scale);
        const auto offset=sub(center,eye);
        const auto radius=std::sqrt(dot(half,half));
        maxDistance_=std::max(maxDistance_,std::sqrt(dot(offset,offset))+radius);
        const float cutoff=surface.alphaCutoff/255.f;
        // Render targets have no immutable albedo available before the scene pass.
        const bool cutout=cutoff>0 && quad.renderTexture==UINT32_MAX;
        if (surface.castShadows && (!cutout || quad.color[3]>=cutoff))
            casters_.push_back({pose,quad.mesh->model,center,radius,quad.id,
                                cutout && quad.texture?&quad:nullptr,cutoff,skin});
        if (skin || (!quad.shader && std::isfinite(quad.mesh->minimumAspect))) {
            volume_.include(center,radius);
            auto& receiver=receivers_.emplace_back(&quad,pose,surface);
            if (!cutout) receiver.surface.alphaCutoff=0;
            hasCutouts_|=cutout;
            unbaked_|=!surface.baked;
        }
    }
    [[nodiscard]] Status publish(const auto& nextVersion,const RenderQuality& quality,
            const Environment& environment,const auto& sources,unsigned mask,
            Programs& programs,const BakedView& bake,
            std::invocable<std::shared_ptr<ShaderPacket>> auto&& receive) {
        if (receivers_.empty()) return {};
        auto& lighting=lighting_;
        lighting.reset();
        if (!std::isfinite(maxDistance_)) return fail("Invalid 3D volume for shadow mapping");
        // Quantize the extent to avoid rebuilding static maps for sub-pixel camera motion.
        const float radius=std::max(2.f,std::ceil(maxDistance_*1.1f));
        // A fully baked view has no direct consumers of static lights.
        // Planar charts may have uncharted faces, and fog still needs direct rays.
        const bool staticDirect=unbaked_ || bake || quality.volumeDensity;
        for (const auto* lamp:sources.lamps) if (lamp->mask&mask) {
            auto status=lighting.add(lamp->pose,lamp->value,quality,eye_,radius,!casters_.empty(),staticDirect);
            if (!status) return status;
        }
        for (const auto* probe:sources.probes) if (probe->mask&mask) {
            if (auto status=lighting.add(probe->pose,probe->value); !status) return status;
        }
        if (!lighting.maps().empty() && !std::ranges::is_sorted(casters_,{},&Caster::order))
            std::ranges::sort(casters_,{},&Caster::order);
        const auto grid=ShadowGrid::layout(unsigned(lighting.maps().size()),quality.shadowSize);
        lighting.layout(grid,environment,quality.hdr());
        auto depth=atlas_.prepare(nextVersion,grid,lighting.maps(),casters_);
        if (!depth) return std::unexpected(depth.error());
        const auto clustered=lighting.clustered();
        auto shader=programs.get(nextVersion,!clustered.empty(),false,bool(bake));
        if (!shader) return std::unexpected(shader.error());

        // Reuse draw buffers once the previous snapshot has been released.
        // Captured frames may retain a packet beyond the next frame.
        if (storage_.use_count()!=1) storage_=std::make_shared<Packet>();
        auto& packet=storage_->shader;
        storage_->skins.clear();
        if (hasCutouts_) {
            auto variant=programs.get(nextVersion,!clustered.empty(),true,bool(bake));
            if (!variant) return std::unexpected(variant.error());
            storage_->cutout=std::move(*variant);
        }
        packet.draws.clear();
        const auto count=receivers_.size();
        packet.program=std::move(*shader);
        packet.words.resize(words*count+paletteWords_);
        packet.draws.reserve(count);
        auto& shadow=packet.images["depthAtlas"];
        shadow=programs.fallback();
        packet.shadows=std::move(*depth);
        auto& cube=packet.images["skyCube"];
        cube=environment.texture?environment.texture:shadow;
        packet.textures={&shadow,&cube};
        if (!clustered.empty()) {
            // Rays travel through cells between the eye and the receivers.
            if (quality.volumeDensity > 0) volume_.include(eye_, 0);
            auto table=grid_.prepare(nextVersion,volume_,clustered,lighting.data.lights[0]);
            if (!table) return std::unexpected(table.error());
            auto& image=packet.images["lightGrid"];
            image=std::move(*table);
            packet.textures.push_back(&image);
        } else {
            packet.images.erase("lightGrid");
            grid_={};
        }
        if (bake) {
            auto& image=packet.images["lightAtlas"];
            image=bake.atlas()?bake.atlas():shadow;
            packet.textures.push_back(&image);
        } else if (packet.images.size()>packet.textures.size()) packet.images.erase("lightAtlas");
        const auto* program=packet.program.get();
        const auto* cutout=storage_->cutout.get();
        std::size_t offset{};
        for (auto& receiver:receivers_) {
            objectData(lighting.data,receiver.pose,receiver.surface,eye_);
            if (bake) bake.write(lighting.data,receiver.quad->id,receiver.pose.position);
            // The six baked irradiance rows only use RGB. Keep the same
            // fixed 240-word shader block on both desktop backends.
            lighting.data.baked[0][3]=quality.volumeDensity;
            lighting.data.baked[1][3]=quality.volumeAnisotropy;
            lighting.data.baked[2][3]=quality.volumeDistance;
            lighting.data.baked[3][3]=receiver.quad->blend == MaterialBlend::Opaque ? quality.screenReflections : 0.f;
            lighting.data.baked[4][3]=receiver.surface.alphaCutoff/255.f;
            const auto* skin=receiver.quad->shader;
            auto block=std::span(packet.words).subspan(offset,words+(skin?skin->words.size():0));
            std::memcpy(block.data(),&lighting.data,sizeof(Parameters));
            offset+=block.size();
            const auto* selected=receiver.surface.alphaCutoff?cutout:program;
            if (skin) {
                auto variant=programs.get(nextVersion,!clustered.empty(),receiver.surface.alphaCutoff!=0,
                                          bool(bake),(*skin->skin)->skinJoints);
                if (!variant) return std::unexpected(variant.error());
                selected=storage_->skins.emplace_back(std::move(*variant)).get();
                std::memcpy(block.data()+words,skin->words.data(),skin->words.size_bytes());
            }
            auto& draw=packet.draws.emplace_back(ShaderDraw{selected,block,packet.textures,packet.shadows.get()});
            receiver.quad->shader=&draw;
        }
        // Expose the shader while keeping both programs alive for captured draws.
        std::forward<decltype(receive)>(receive)(std::shared_ptr<ShaderPacket>(storage_,&packet));
        return {};
    }
};
}
