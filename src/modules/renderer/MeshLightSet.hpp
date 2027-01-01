#pragma once

#include "MeshShadowAtlas.hpp"
#include <Alpha/Engine/RenderQuality.hpp>

namespace Alpha::Engine::Render::pbr {

struct Environment {
    Asset<Texture> texture;
    unsigned columns{},rows{};

    [[nodiscard]] Status load(AssetReader assets,const RenderQuality& quality) {
        if (quality.environment.empty()) return {};
        auto loaded=AssetRefView<Texture>{quality.environment}.load(assets);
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
    std::vector<LightRecord> overflow_;
    unsigned lightCount_{},probeCount_{};
    std::array<ShadowProjection,maxShadowTiles> maps_{};
    unsigned count_{};
public:
    Parameters data{};
    void reset() {
        lightCount_=probeCount_=count_=0;
        data={};
        overflow_.clear();
    }
    std::span<const LightRecord> clustered() const { return overflow_; }
    std::span<const ShadowProjection> maps() const { return {maps_.data(),count_}; }

    [[nodiscard]] Status add(const Transform& pose,const Light3D& lamp,const RenderQuality& quality,
                              Vec3 eye,float radius,bool casters,bool staticDirect=true) {
        using namespace light3d;
        if (!lamp.valid() || !finite(pose.position) || !finite(pose.rotation)) return fail("Invalid Light3D");
        if (lamp.baked && !staticDirect) return {};
        if (lightCount_==inlineLights) overflow_.assign(std::begin(data.lights),std::end(data.lights));
        auto& fields=lightCount_<inlineLights?data.lights[lightCount_]:overflow_.emplace_back();
        ++lightCount_;
        const bool sun=lamp.kind==Light3D::Directional, point=lamp.kind==Light3D::Point;
        const auto back=point?Vec3{}:axes(pose.rotation).back;
        const auto start=sun?Vec3{}:pose.position;
        fields[0]=row(start,float(lamp.kind));
        fields[1]=row(back,sun?0.f:1.f/(lamp.range*lamp.range));
        fields[2]=row(mul(rgb(lamp.color),lamp.intensity),float(lamp.baked));
        const auto cone=lamp.kind==Light3D::Spot ? lamp.outerAngle*Basis::rad : 0.f;
        fields[3]={std::cos(lamp.innerAngle*Basis::rad),std::cos(cone),0,0};
        if (!quality.shadowSize || !lamp.shadows || !casters) return {};
        const unsigned faces=sun?quality.cascades:point?6u:1u;
        if (sun && (!faces || faces>4)) return fail("Directional lights require one to four cascades");
        // A light still illuminates the scene when its full set of faces cannot fit.
        if (faces>maxShadowTiles-count_) return {};
        fields[3][2]=float(count_);
        fields[3][3]=float(faces);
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
        if (!probe.valid() || !finite(pose.position)) return fail("Invalid ReflectionProbe3D");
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

}
