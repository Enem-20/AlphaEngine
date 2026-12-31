#pragma once

#include <Alpha/Engine/BakedLighting3D.hpp>

namespace Alpha::Engine {

// A planar chart in world space. Local +Z faces the light, and scale.x/y
// are the full extents. The caster ID refers to Lighting3D's shadow proxies.
struct LightmapPlane3D {
    std::uint64_t receiver{};
    Transform plane{};
    unsigned caster{};
    Vec3 albedo{.7f,.7f,.7f}, emission{};
};

struct LightBakeSettings3D {
    unsigned resolution{32}, patches{2};
    float bounce{1};
    LightProbeGrid3D probes{};
};

// Offline or level-load work only. One deterministic Lambertian bounce from
// area patches, using the same direct lights and BVH as the scene preview.
class LightBaker3D {
    struct Patch {
        Vec3 center, normal, radiance;
        float area;
    };
    const Lighting3D& lights_;
    std::vector<Patch> patches_;

    static bool valid(const LightmapPlane3D& face) {
        using namespace light3d;
        const auto size=face.plane.scale;
        auto bounded=[](Vec3 v,float max) {
            return v.x>=0 && v.y>=0 && v.z>=0 && v.x<=max && v.y<=max && v.z<=max;
        };
        return face.receiver && finite(face.plane.position) && finite(face.plane.rotation) &&
            size.x>=1e-5f && size.y>=1e-5f && size.x<=1e8f && size.y<=1e8f &&
            bounded(face.albedo,1) && bounded(face.emission,65536);
    }

    static void raster(const LightmapPlane3D& face,unsigned side,auto visit) {
        using namespace light3d;
        const auto basis=axes(face.plane.rotation);
        const auto scale=face.plane.scale;
        for (unsigned y=0;y<side;++y) for (unsigned x=0;x<side;++x) {
            const float u=((x+.5f)/side-.5f)*scale.x;
            const float v=((y+.5f)/side-.5f)*scale.y;
            visit(x,y,add(face.plane.position,basis.world({u,v,0})),basis.back);
        }
    }

    void emit(const LightmapPlane3D& face,unsigned side,float bounce) {
        using namespace light3d;
        const auto size=face.plane.scale;
        const float area=size.x*size.y/float(side*side);
        raster(face,side,[&](unsigned,unsigned,Vec3 p,Vec3 n) {
            const auto direct=lights_.staticIrradiance(face.caster,p,n);
            const auto color=mul(add(mul(direct,face.albedo),face.emission),bounce);
            if (color.x || color.y || color.z) patches_.push_back({p,n,color,area});
        });
    }

    Vec3 evaluate(unsigned caster,Vec3 p,Vec3 n) const {
        using namespace light3d;
        Vec3 sum=lights_.staticIrradiance(caster,p,n);
        for (const auto& patch:patches_) {
            const auto offset=sub(patch.center,p);
            const float d2=dot(offset,offset);
            if (!(d2>1e-10f && std::isfinite(d2))) continue;
            const float distance=std::sqrt(d2);
            const auto incoming=mul(offset,1.f/distance);
            const float a=dot(n,incoming), b=-dot(patch.normal,incoming);
            if (a<=0 || b<=0 || lights_.occluded(caster,p,incoming,distance)) continue;
            // A finite disk form factor keeps the near-field response bounded.
            const float weight=a*b*patch.area/(3.14159265f*d2+patch.area);
            sum=add(sum,mul(patch.radiance,weight));
        }
        return sum;
    }

    bool fill(LightField3D& out,const LightmapPlane3D& face,unsigned index,std::span<Vec3> tile) const {
        using namespace light3d;
        const auto side=out.resolution_;
        const auto basis=axes(face.plane.rotation);
        const auto size=face.plane.scale;
        const unsigned columns=out.width_/side;
        auto& map=out.maps_[index];
        map={face.receiver,(index%columns)*side,(index/columns)*side,face.plane.position,
             mul(basis.right,1.f/size.x),mul(basis.up,1.f/size.y),basis.back,.0001f};
        raster(face,side,[&](unsigned x,unsigned y,Vec3 p,Vec3 n) {
            const auto v=evaluate(face.caster,p,n);
            tile[x+y*side]=v;
            map.range=std::max({map.range,v.x,v.y,v.z});
        });
        if (!std::isfinite(map.range)) return false;
        for (unsigned y=0;y<side;++y) for (unsigned x=0;x<side;++x) {
            const auto color=tile[x+y*side];
            if (!finite(color)) return false;
            const unsigned c=pack(mul(color,1.f/map.range));
            auto* pixel=out.pixels_.data()+4*(map.x+x+out.width_*(map.y+y));
            pixel[0]=std::uint8_t(c>>16);
            pixel[1]=std::uint8_t(c>>8);
            pixel[2]=std::uint8_t(c);
            pixel[3]=255;
        }
        return true;
    }

    bool probes(LightField3D& out) const {
        const auto& g=out.grid_;
        static constexpr Vec3 normals[]{{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
        out.probes_.resize(g.x*g.y*g.z);
        auto next=out.probes_.begin();
        for (unsigned z=0;z<g.z;++z) for (unsigned y=0;y<g.y;++y) for (unsigned x=0;x<g.x;++x) {
            auto point=[](float low,float high,unsigned i,unsigned count) {
                return std::lerp(low,high,float(i)/float(count-1));
            };
            Vec3 p{point(g.low.x,g.high.x,x,g.x),point(g.low.y,g.high.y,y,g.y),point(g.low.z,g.high.z,z,g.z)};
            auto& sample=*next++;
            for (unsigned i=0;i<6;++i) {
                sample[i]=evaluate(0,p,normals[i]);
                if (!light3d::finite(sample[i])) return false;
            }
        }
        return true;
    }

public:
    explicit LightBaker3D(const Lighting3D& scene) : lights_(scene) {}

    Result<BakedLighting3D> bake(std::span<const LightmapPlane3D> planes,LightBakeSettings3D settings={}) {
        const unsigned side=settings.resolution;
        if (side<2 || side>512 || !settings.patches || settings.patches>8 ||
            !(settings.bounce>=0 && settings.bounce<=1) || !settings.probes.valid() ||
            (planes.empty() && settings.probes.empty()))
            return fail("Invalid lightmap or probe settings");
        const unsigned limit=2048/side;
        if (planes.size()>limit*limit || planes.size()>4096)
            return fail("Lightmap atlas exceeds its budget");
        auto data=std::shared_ptr<LightField3D>(new LightField3D);
        data->grid_=settings.probes;
        patches_.clear();
        if (!planes.empty()) {
            const auto count=unsigned(planes.size());
            data->maps_.resize(count);
            for (unsigned i=0;i<count;++i) {
                if (!valid(planes[i])) return fail("Invalid lightmap plane");
                data->maps_[i].receiver=planes[i].receiver;
            }
            std::ranges::sort(data->maps_,{},&LightField3D::Map::receiver);
            for (unsigned i=1;i<count;++i)
                if (data->maps_[i].receiver==data->maps_[i-1].receiver)
                    return fail("Duplicate lightmap receiver");
            const unsigned columns=unsigned(std::ceil(std::sqrt(float(count))));
            data->width_=columns*side;
            data->height_=(1+(count-1)/columns)*side;
            data->resolution_=side;
            data->pixels_.resize(4*data->width_*data->height_);
            std::vector<Vec3> tile(side*side);
            if (settings.bounce>0) for (const auto& face:planes)
                emit(face,settings.patches,settings.bounce);
            for (unsigned i=0;i<count;++i) if (!fill(*data,planes[i],i,tile))
                return fail("Non-finite lightmap sample");
            std::ranges::sort(data->maps_,{},&LightField3D::Map::receiver);
        }
        if (!probes(*data)) return fail("Non-finite light probe");
        return BakedLighting3D{std::move(data)};
    }
};

}
