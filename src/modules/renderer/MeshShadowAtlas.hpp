#pragma once

#include "MeshPbr.hpp"
#include <Alpha/Engine/Lighting3D.hpp>
#include <algorithm>
#include <atomic>
#include <memory>

namespace Alpha::Engine::Render::pbr {

// Directional cascades are orthographic, local lights are perspective. The shader
// reconstructs these same axes in visibility() before looking up depth.
struct ShadowProjection {
    Vec3 center{}, forward{};
    float extent{}, depthScale{};
    bool perspective{};

    auto key() const {
        return std::array{center.x,center.y,center.z,forward.x,forward.y,forward.z,extent,depthScale,float(perspective)};
    }
};

struct Caster {
    Transform pose;
    const Model* geometry;
    std::uint64_t version;
    Vec3 center{};
    float radius{-1};

    struct Key {
        std::uint64_t version;
        std::array<float,9> pose;
        bool operator==(const Key&) const = default;
    };
    Key key() const {
        return {version,{pose.position.x,pose.position.y,pose.position.z,pose.rotation.x,pose.rotation.y,
                         pose.rotation.z,pose.scale.x,pose.scale.y,pose.scale.z}};
    }
};

struct ShadowGrid {
    unsigned side{}, columns{}, rows{};
    bool operator==(const ShadowGrid&) const = default;
    static ShadowGrid layout(unsigned count,unsigned size) {
        if (!count) return {1,1,1};
        if (count>maxShadowTiles || size>4096) return {};
        unsigned columns = 1;
        while (columns*columns < count) ++columns;
        // A 4k atlas bounds CPU and GPU allocations to 64 MiB per pass.
        while (size*columns>4096) size/=2;
        return {size,columns,(count+columns-1)/columns};
    }
};

class DepthTile {
    using Point = Vec3;
    std::uint8_t* pixels_;
    int side_, pitch_;
    ShadowProjection projection_;
    Vec3 right_, up_;

    Point project(Point p) const {
        using namespace light3d;
        const auto delta = sub(p,projection_.center);
        const float depth = dot(delta,projection_.forward);
        return {dot(delta,right_),dot(delta,up_),depth};
    }

    Point screen(Point p) const {
        const float factor = projection_.perspective ? 1.f/p.z : 1.f;
        return {(p.x*factor+.5f)*side_, (p.y*factor+.5f)*side_,
                projection_.perspective ? factor : .5f+p.z*projection_.depthScale};
    }
    void triangle(Point a, Point b, Point c) {
        using namespace light3d;
        a=screen(a);
        b=screen(b);
        c=screen(c);
        if (!finite(a) || !finite(b) || !finite(c)) return;
        auto lower=[&](float x,float y,float z){return int(std::clamp(std::min({x,y,z}),0.f,float(side_)));};
        auto upper=[&](float x,float y,float z){return int(std::clamp(std::max({x,y,z})+1.f,0.f,float(side_)));};
        const int x0=lower(a.x,b.x,c.x), x1=upper(a.x,b.x,c.x);
        const int y0=lower(a.y,b.y,c.y), y1=upper(a.y,b.y,c.y);
        if (x0>=x1 || y0>=y1) return;
        const Point u=sub(b,a), v=sub(c,a);
        const float area=u.x*v.y-u.y*v.x;
        if (std::abs(area)<1e-9f || !std::isfinite(area)) return;
        const float invArea = 1.f/area;
        for(int y=y0;y<y1;++y) {
            auto* pixel=pixels_+4*(y*pitch_+x0);
            const float dy = y+.5f-a.y;
            for(int x=x0;x<x1;++x,pixel+=4) {
                const float dx=x+.5f-a.x;
                const float bWeight=(dx*v.y-dy*v.x)*invArea;
                const float cWeight=(u.x*dy-u.y*dx)*invArea;
                if (bWeight<0 || cWeight<0 || bWeight+cWeight>1.f) continue;
                const float sample=a.z+bWeight*u.z+cWeight*v.z;
                // Perspective interpolation is linear in reciprocal view depth.
                const float depth=projection_.perspective ? projection_.depthScale/sample : sample;
                if (!(depth>=0 && depth<1)) continue;
                const auto encoded=unsigned(depth*16777215.f);
                const auto previous=(unsigned(pixel[0])<<16) | (unsigned(pixel[1])<<8) | pixel[2];
                if (encoded>=previous) continue;
                pixel[0]=std::uint8_t(encoded>>16);
                pixel[1]=std::uint8_t(encoded>>8);
                pixel[2]=std::uint8_t(encoded);
            }
        }
    }
    void clipped(Point a,Point b,Point c) {
        using namespace light3d;
        constexpr float nearPlane=.0001f;
        if (!projection_.perspective || (a.z>=nearPlane && b.z>=nearPlane && c.z>=nearPlane))
            return triangle(a,b,c);
        if (a.z<nearPlane && b.z<nearPlane && c.z<nearPlane) return;
        Point polygon[4];
        unsigned count{};
        auto previous=c;
        for (const auto& current : {a,b,c}) {
            if ((previous.z<nearPlane)!=(current.z<nearPlane)) {
                auto p=mix(previous,current,(nearPlane-previous.z)/(current.z-previous.z));
                p.z=nearPlane;
                polygon[count++]=p;
            }
            if (current.z>=nearPlane) polygon[count++]=current;
            previous=current;
        }
        for (unsigned j=2;j<count;++j) triangle(polygon[0],polygon[j-1],polygon[j]);
    }
public:
    DepthTile(std::span<std::uint8_t> pixels,ShadowGrid grid,unsigned slot,ShadowProjection projection):
        pixels_(pixels.data()+4*grid.side*(slot%grid.columns+slot/grid.columns*grid.side*grid.columns)),
        side_(int(grid.side)),pitch_(int(grid.side*grid.columns)),projection_(projection) {
        using namespace light3d;
        const Vec3 hint=std::abs(projection.forward.y)<.99f?Vec3{0,1,0}:Vec3{1,0,0};
        const auto right=unit(cross(hint,projection.forward));
        right_=mul(right,.5f/projection.extent);
        up_=mul(cross(projection.forward,right),.5f/projection.extent);
    }
    // Conservative sphere bounds reject whole meshes before vertex projection.
    // The extra radius in Z makes the perspective test safe across the near plane.
    bool outside(const Caster& caster) const {
        if (caster.radius<0) return false;
        const auto p=project(caster.center);
        const auto r=caster.radius;
        if (projection_.perspective && (p.z+r<=0 || (p.z-r)*projection_.depthScale>=1)) return true;
        const auto depth=projection_.perspective?p.z+r:1.f;
        const auto limit=.5f*(depth+r/projection_.extent);
        return std::abs(p.x)>limit || std::abs(p.y)>limit;
    }
    bool raster(const Caster& caster, std::vector<Vec3>& projected) {
        if (outside(caster)) return true;
        using namespace light3d;
        const auto& model=*caster.geometry;
        const auto& pose=caster.pose;
        const auto basis=axes(pose.rotation);
        if (model.indices.size()%3) return false;
        projected.clear();
        projected.reserve(model.vertices.size());
        for (const auto& vertex:model.vertices) {
            const auto local=mul(Vec3{vertex.x,vertex.y,vertex.z},pose.scale);
            projected.push_back(project(add(pose.position,basis.world(local))));
        }
        for (std::size_t i=0;i<model.indices.size();i+=3) {
            const auto a=model.indices[i], b=model.indices[i+1], c=model.indices[i+2];
            if (a>=projected.size() || b>=projected.size() || c>=projected.size()) return false;
            clipped(projected[a],projected[b],projected[c]);
        }
        return true;
    }
};

// Keep immutable snapshots alive until both render backends release their frames.
// Camera and geometry changes invalidate depth. Material colors do not.
class ShadowAtlas {
    struct Image {
        std::atomic_size_t refs{1};
        std::vector<std::uint8_t> pixels;
        Texture view;
        explicit Image(ShadowGrid grid) :
            pixels(std::size_t(grid.columns)*grid.rows*grid.side*grid.side*4,255),
            view{grid.columns*grid.side,grid.rows*grid.side,pixels} {}
        static void retain(void* p) noexcept { static_cast<Image*>(p)->refs.fetch_add(1,std::memory_order_relaxed); }
        static void release(void* p) noexcept {
            auto* image=static_cast<Image*>(p);
            if (image->refs.fetch_sub(1,std::memory_order_acq_rel)==1) delete image;
        }
    };
    Asset<Texture> cached_;
    ShadowGrid grid_;
    std::vector<ShadowProjection> projections_;
    std::vector<Caster::Key> casters_;
public:
    [[nodiscard]] Result<Asset<Texture>> prepare(const Host& host,ShadowGrid grid,
            std::span<const ShadowProjection> maps,std::span<const Caster> casters) {
        if (maps.empty()) casters={};
        if (!grid.side || !grid.columns || !grid.rows || grid.columns>4 || grid.rows>4 ||
            grid.side>4096/std::max(grid.columns,grid.rows) || maps.size()>grid.columns*grid.rows)
            return fail("Invalid 3D shadow grid");
        if (cached_ && grid_==grid && std::ranges::equal(maps,projections_,{},&ShadowProjection::key,&ShadowProjection::key) &&
            std::ranges::equal(casters,casters_,[](const Caster& caster, const Caster::Key& key) {
                return caster.version && caster.key()==key;
            })) return cached_;
        const auto version=host.nextResourceVersion ? host.nextResourceVersion(host.context) : 0;
        if (!version) return fail("Missing shadow atlas resource version");
        auto image=std::make_unique<Image>(grid);
        // Each map owns disjoint pixels. Small jobs use the calling thread.
        auto raster=[&](std::size_t i) noexcept -> Status {
            std::vector<Vec3> scratch;
            DepthTile tile(image->pixels,grid,unsigned(i),maps[i]);
            for (const auto& caster:casters)
                if (!tile.raster(caster,scratch)) return fail("Invalid triangle in 3D shadow caster");
            return {};
        };
        if (maps.size()>1 && grid.side>=128 && host.jobs.dispatch && host.jobs.workerCount>1) {
            if (auto status=host.jobs.parallelFor(maps.size(),raster,1); !status)
                return std::unexpected(status.error());
        } else for (unsigned i=0;i<maps.size();++i) {
            if (auto status=raster(i); !status) return std::unexpected(status.error());
        }
        auto* owner=image.release();
        auto asset=Asset<Texture>::take({Texture::assetType,sizeof(Texture),alignof(Texture),&owner->view,
                                         version,owner,Image::retain,Image::release});
        if (!asset) return std::unexpected(asset.error());
        cached_=std::move(*asset);
        grid_=grid;
        projections_.assign(maps.begin(),maps.end());
        casters_.clear();
        for (const auto& caster:casters) casters_.push_back(caster.key());
        return cached_;
    }
};

}
