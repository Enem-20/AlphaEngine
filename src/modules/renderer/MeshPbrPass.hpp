#pragma once

#include "MeshBounds.hpp"
#include "MeshShadowAtlas.hpp"
#include <Alpha/Engine/RenderQuality.hpp>
#include <cstring>

namespace Alpha::Engine::Render::pbr {

struct Environment {
    Asset<Texture> texture;
    unsigned columns{},rows{};

    [[nodiscard]] Status load(AssetReader assets,const RenderQuality& quality) {
        if (quality.environment.empty()) return {};
        auto loaded=assets.load<Texture>(quality.environment);
        if (!loaded) return fail(loaded.error());
        const auto& image=**loaded;
        if (!image.width || !image.height || image.pixels.size()%4 ||
            image.pixels.size()/4!=std::uint64_t(image.width)*image.height)
            return fail("Invalid reflection cube texture");
        for (unsigned n:{6,3,2,1}) {
            const auto m=6/n;
            if (image.width%n || image.height%m || image.width/n!=image.height/m) continue;
            columns=n;
            rows=m;
            texture=std::move(*loaded);
            return {};
        }
        return fail("Reflection cube requires six equal square faces in a strip or 3x2 / 2x3 grid");
    }
};

inline Row row(Vec3 v,float w=0) { return {v.x,v.y,v.z,w}; }

inline void objectData(Parameters& data,const Transform& pose,const Surface3D& surface,Vec3 eye) {
    const auto basis=light3d::axes(pose.rotation);
    data.positionRoughness=row(pose.position,surface.roughness);
    data.axesScale[0]=row(basis.right,pose.scale.x);
    data.axesScale[1]=row(basis.up,pose.scale.y);
    data.axesScale[2]=row(basis.back,pose.scale.z);
    data.eyeMetallic=row(eye,surface.metallic);
    data.finish={surface.emissive,surface.reflection,float(surface.receiveShadows),float(surface.baked)};
    if (!surface.baked) return;
    const unsigned baked[]={surface.bakePX,surface.bakeNX,surface.bakePY,surface.bakeNY,surface.bakePZ,surface.bakeNZ};
    for (unsigned i=0;i<6;++i) data.baked[i]=row(light3d::rgb(baked[i]));
}

class LightSet {
    unsigned lightCount_{},probeCount_{};
    std::array<ShadowProjection,maxShadowTiles> maps_{};
    unsigned count_{};
public:
    Parameters data{};
    std::span<const ShadowProjection> maps() const { return {maps_.data(),count_}; }

    [[nodiscard]] Status add(const Transform& pose,const Light3D& lamp,const RenderQuality& quality,
                              Vec3 eye,float radius,bool casters) {
        using namespace light3d;
        if (lightCount_>=maxLights) return fail("Per-pixel lighting supports up to eight lights per view");
        if (!lamp.valid()) return fail("Invalid Light3D");
        auto& fields=data.lights[lightCount_++];
        const bool sun=lamp.kind==Light3D::Directional, point=lamp.kind==Light3D::Point;
        const auto back=point?Vec3{}:axes(pose.rotation).back;
        const auto start=sun?eye:pose.position;
        fields[0]=row(start,float(lamp.kind));
        fields[1]=row(back,sun?0.f:1.f/(lamp.range*lamp.range));
        fields[2]=row(mul(rgb(lamp.color),lamp.intensity),float(lamp.baked));
        const auto cone=lamp.kind==Light3D::Spot ? lamp.outerAngle*Basis::rad : 0.f;
        if (!quality.shadowSize || !lamp.shadows || !casters) {
            fields[3]={std::cos(lamp.innerAngle*Basis::rad),std::cos(cone),0,0};
            return {};
        }
        const unsigned faces=sun?quality.cascades:point?6u:1u;
        if (sun && (!faces || faces>4)) return fail("Directional lights require one to four cascades");
        if (faces>maxShadowTiles-count_) return fail("3D light shadow atlas exceeds sixteen faces per view");
        fields[3]={std::cos(lamp.innerAngle*Basis::rad),std::cos(cone),float(count_),float(faces)};
        if (sun) {
            // Camera-centered nested orthographic maps. Keep their light-space grids stable until
            // the eye crosses a texel, even if the scene contains a very distant caster.
            const float first=radius/float(1u<<(faces-1));
            const float step=first*2.f/quality.shadowSize;
            auto snap=[&](float p) { return std::round(p/step)*step; };
            const Vec3 anchor{snap(eye.x),snap(eye.y),snap(eye.z)};
            fields[0]=row(anchor,float(lamp.kind));
            fields[4]={first,.5f/radius,0,0};
            for(unsigned i=0;i<faces;++i)
                maps_[count_++]={anchor,mul(back,-1),first*float(1u<<i),.5f/radius,false};
        } else {
            static constexpr Vec3 directions[]{{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
            const float slope=point?1.f:std::max(.0001f,std::tan(cone));
            fields[4]={slope,1.f/lamp.range,0,0};
            for(unsigned i=0;i<faces;++i)
                maps_[count_++]={start,point?directions[i]:mul(back,-1),slope,1.f/lamp.range,true};
        }
        return {};
    }

    [[nodiscard]] Status add(const Transform& pose,const ReflectionProbe3D& probe) {
        using namespace light3d;
        if (probeCount_>=maxProbes) return fail("Per-pixel lighting supports up to two probes per view");
        if (!probe.valid()) return fail("Invalid ReflectionProbe3D");
        auto& fields=data.probes[probeCount_++];
        fields[0]=row(pose.position,1.f/(probe.range*probe.range));
        fields[1]=row(mul(rgb(probe.sky),probe.intensity));
        fields[2]=row(mul(rgb(probe.ground),probe.intensity));
        return {};
    }

    void layout(ShadowGrid grid,const Environment& environment,bool linear) {
        data.counts={float(lightCount_),float(probeCount_),float(environment.columns),float(environment.rows)};
        data.shadowGrid={float(grid.side),float(grid.columns),grid.side>=128?1.f:0.f,float(linear)};
    }
};

// Per-camera transient data. Only immutable texture snapshots and storage capacity survive a frame.
class Pass {
    struct Receiver { Quad* quad; Transform pose; Surface3D surface; };
    std::vector<Receiver> receivers_;
    std::vector<Caster> casters_;
    ShadowAtlas atlas_;
    std::shared_ptr<ShaderPacket> storage_;
    float maxDistance_{};
    Vec3 eye_{};

public:
    void clear() {
        receivers_.clear();
        casters_.clear();
        maxDistance_=0;
    }
    bool empty() const { return receivers_.empty(); }

    void record(Quad& quad,const Transform& pose,const MeshBounds& bounds,
                const Model& model,Vec3 eye,const Surface3D& surface) {
        using namespace light3d;
        eye_=eye;
        const auto center=add(pose.position,axes(pose.rotation).world(mul(bounds.center(),pose.scale)));
        const auto half=mul(bounds.half(),pose.scale);
        const auto offset=sub(center,eye);
        const auto radius=std::sqrt(dot(half,half));
        maxDistance_=std::max(maxDistance_,std::sqrt(dot(offset,offset))+radius);
        if (surface.castShadows)
            casters_.push_back({pose,&model,quad.mesh->model?quad.mesh->model->version():0,center,radius});
        if (!quad.shader && std::isfinite(quad.mesh->minimumAspect))
            receivers_.push_back({&quad,pose,surface});
    }
    [[nodiscard]] Status publish(const Host& host,const RenderQuality& quality,
            const Environment& environment,const auto& bins,unsigned mask,
            const ProgramPtr& program,Snapshot& scene) {
        if (receivers_.empty()) return {};
        LightSet lighting;
        if (!std::isfinite(maxDistance_)) return fail("Invalid 3D volume for shadow mapping");
        // Quantize the extent to avoid rebuilding static maps for sub-pixel camera motion.
        const float radius=std::max(2.f,std::ceil(maxDistance_*1.1f));
        for (const auto& bin:bins) {
            for (const auto& lamp:bin.lamps) if (lamp.mask&mask) {
                auto status=lighting.add(lamp.pose,lamp.value,quality,eye_,radius,!casters_.empty());
                if (!status) return status;
            }
            for (const auto& probe:bin.probes) if (probe.mask&mask) {
                if (auto status=lighting.add(probe.pose,probe.value); !status) return status;
            }
        }
        const auto grid=ShadowGrid::layout(unsigned(lighting.maps().size()),quality.shadowSize);
        lighting.layout(grid,environment,quality.hdr());
        auto depth=atlas_.prepare(host,grid,lighting.maps(),casters_);
        if (!depth) return std::unexpected(depth.error());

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
        shadow=std::move(*depth);
        auto& cube=packet->images["skyCube"];
        cube=environment.texture?environment.texture:shadow;
        packet->textures={&shadow,&cube};
        std::size_t offset{};
        for (auto& receiver:receivers_) {
            objectData(lighting.data,receiver.pose,receiver.surface,eye_);
            auto block=std::span(packet->words).subspan(offset,words);
            std::memcpy(block.data(),&lighting.data,sizeof(Parameters));
            offset+=words;
            auto& draw=packet->draws.emplace_back(ShaderDraw{program.get(),block,packet->textures});
            receiver.quad->shader=&draw;
        }
        scene.shaders.push_back(packet);
        return {};
    }
};
}
