#pragma once

#include <Alpha/Contracts/Asset.hpp>
#include <Alpha/Engine/Lighting3D.hpp>
#include <Alpha/Engine/detail/RecordReflection.hpp>
#include <array>
#include <memory>
#include <tuple>

namespace Alpha::Engine {

struct LightProbeGrid3D {
    Vec3 low{}, high{};
    unsigned x{}, y{}, z{};

    bool empty() const { return !x && !y && !z; }
    bool valid() const {
        if (empty()) return true;
        const auto extent=light3d::sub(high,low);
        return x>=2 && y>=2 && z>=2 && x<=256 && y<=256 && z<=256 && x*y*z<=65536 &&
            light3d::finite(low) && light3d::finite(high) && light3d::finite(extent) &&
            extent.x>=1e-6f && extent.y>=1e-6f && extent.z>=1e-6f;
    }
};

// An immutable bake can be shared between the scene, a worker and retained frames.
// The atlas stores linear RGB8 with a separate HDR multiplier for each tile.
class LightField3D {
public:
    struct Map {
        std::uint64_t receiver{};
        unsigned x{}, y{};
        Vec3 center{}, u{}, v{}, normal{};
        float range{};
    };
    // World-space irradiance along +X, -X, +Y, -Y, +Z, -Z.
    using Probe = std::array<Vec3,6>;

    const Map* find(std::uint64_t receiver) const {
        const auto it=std::ranges::lower_bound(maps_,receiver,{},&Map::receiver);
        return it!=maps_.end() && it->receiver==receiver ? &*it : nullptr;
    }
    Texture atlas() const { return {width_,height_,pixels_}; }
    unsigned resolution() const { return resolution_; }
    const LightProbeGrid3D& grid() const { return grid_; }

    // Outside the volume the renderer retains regular lighting.
    bool sample(Vec3 p, Probe& output) const {
        const auto& g=grid_;
        if (probes_.empty() || !(p.x>=g.low.x && p.x<=g.high.x && p.y>=g.low.y &&
                                 p.y<=g.high.y && p.z>=g.low.z && p.z<=g.high.z)) return false;
        struct Axis { unsigned index; float fraction; };
        auto axis=[](float position,float low,float high,unsigned count) {
            const float coord=(position-low)/(high-low)*float(count-1);
            const auto index=std::min(unsigned(coord),count-2);
            return Axis{index,coord-float(index)};
        };
        const auto x=axis(p.x,g.low.x,g.high.x,g.x);
        const auto y=axis(p.y,g.low.y,g.high.y,g.y);
        const auto z=axis(p.z,g.low.z,g.high.z,g.z);
        const auto* base=probes_.data()+x.index+g.x*(y.index+g.y*z.index);
        for (unsigned i=0;i<6;++i) {
            auto layer=[&](const Probe* row) {
                const auto a=light3d::mix(row[0][i],row[1][i],x.fraction);
                const auto b=light3d::mix(row[g.x][i],row[g.x+1][i],x.fraction);
                return light3d::mix(a,b,y.fraction);
            };
            output[i]=light3d::mix(layer(base),layer(base+g.x*g.y),z.fraction);
        }
        return true;
    }

private:
    friend class LightBaker3D;
    LightField3D() = default;
    unsigned width_{}, height_{}, resolution_{};
    std::vector<Map> maps_;
    std::vector<std::uint8_t> pixels_;
    LightProbeGrid3D grid_;
    std::vector<Probe> probes_;
};

// Attach beside RenderQuality. Immutable lighting data is a scene resource.
// Rebind the field after loading a save or re-creating the level.
struct BakedLighting3D {
    static constexpr auto type = "Alpha.BakedLighting3D.v1";
#if ALPHA_HAS_STATIC_REFLECTION
    [[=transient]]
#endif
    std::shared_ptr<const LightField3D> field;
    float intensity{1};
    static auto fields(auto& value) { return std::tie(value.intensity); }
};

}
