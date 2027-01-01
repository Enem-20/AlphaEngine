#pragma once

#include "MeshPbr.hpp"
#include "RenderTypes.hpp"
#include <Alpha/Engine/Lighting3D.hpp>
#include <algorithm>
#include <cstring>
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
    const Asset<Model>* model;
    Vec3 center{};
    float radius{-1};
    std::uint64_t object{};
    const Quad* masked{};
    float cutoff{};
    const ShaderDraw* skin{};
    MeshHandle handle() const { return model ? model->handle() : MeshHandle{}; }
    auto order() const { return std::pair{handle(),object}; }

    struct Key {
        MeshHandle mesh;
        std::array<float,9> pose;
        unsigned mask{};
        unsigned skin{};
    };
    Key key(unsigned mask=0,unsigned palette=0) const {
        return {handle(),{pose.position.x,pose.position.y,pose.position.z,pose.rotation.x,pose.rotation.y,
                         pose.rotation.z,pose.scale.x,pose.scale.y,pose.scale.z},mask,palette};
    }
    bool matchesMask(const ShadowMask& mask) const {
        return masked && masked->texture && mask.texture.handle()==masked->texture->handle() &&
               mask.filter==masked->filter && mask.uv==masked->uv &&
               mask.alpha[0]==masked->color[3] && mask.alpha[1]==cutoff;
    }
    bool matches(const Key& prior,const ShadowPlan& plan) const {
        const auto current=key();
        if (prior.mesh!=current.mesh || prior.pose!=current.pose) return false;
        if (bool(skin)!=bool(prior.skin)) return false;
        if (skin) {
            const auto& saved=plan.skins[prior.skin-1];
            if (saved.stream!=*skin->skin || saved.rows.size()!=skin->words.size() ||
                std::memcmp(saved.rows.data(),skin->words.data(),skin->words.size_bytes())) return false;
        }
        // Geometry outside every tile stays outside until the pose or projections change.
        if (prior.mask==UINT32_MAX) return true;
        if (!prior.mask) return !masked;
        return matchesMask(plan.masks[prior.mask-1]);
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
        // A 4k atlas bounds depth storage to 64 MiB per pass.
        while (size*columns>4096) size/=2;
        return {size,columns,(count+columns-1)/columns};
    }
};

// Produce local-space clip rows directly. The GPU interpolates linear depth
// across clipped triangles, including near-plane crossings of cube faces.
class ShadowView {
    ShadowProjection map_;
    Vec3 right_, up_;
public:
    explicit ShadowView(ShadowProjection map) : map_(map) {
        using namespace light3d;
        const Vec3 hint=std::abs(map.forward.y)<.99f?Vec3{0,1,0}:Vec3{1,0,0};
        right_=unit(cross(hint,map.forward));
        up_=cross(map.forward,right_);
    }
    bool intersects(const Caster& caster) const {
        using namespace light3d;
        if (caster.radius<0) return true;
        const auto offset=sub(caster.center,map_.center);
        const auto r=caster.radius, z=dot(offset,map_.forward);
        if (map_.perspective) {
            if (z+r<=0 || (z-r)*map_.depthScale>=1) return false;
        } else if ((std::abs(z)-r)*map_.depthScale>.5f) return false;
        const auto limit=map_.extent*(map_.perspective?z+r:1.f)+r;
        return std::abs(dot(offset,right_))<=limit && std::abs(dot(offset,up_))<=limit;
    }
    ShadowDraw draw(unsigned modelIndex,const Transform& pose) const {
        using namespace light3d;
        const auto basis=axes(pose.rotation);
        const auto origin=sub(pose.position,map_.center);
        auto row=[&](Vec3 axis,float scale,float bias=0.f) -> Row {
            const auto v=mul(axis,scale);
            return {dot(basis.right,v)*pose.scale.x,dot(basis.up,v)*pose.scale.y,
                    dot(basis.back,v)*pose.scale.z,dot(origin,v)+bias};
        };
        return {modelIndex,row(right_,1/map_.extent),row(up_,1/map_.extent),
                map_.perspective?row(map_.forward,1):Row{0,0,0,1},
                row(map_.forward,map_.depthScale,map_.perspective?0.f:.5f)};
    }
};

class ShadowAtlas {
    using Plan=std::shared_ptr<const ShadowPlan>;
    Plan cached_;
    ShadowGrid grid_;
    std::vector<ShadowProjection> projections_;
    std::vector<Caster::Key> casters_;

    std::vector<ShadowView> views_;
public:
    [[nodiscard]] Result<Plan> prepare(const auto& nextVersion,ShadowGrid grid,
            std::span<const ShadowProjection> maps,std::span<const Caster> casters) {
        if (maps.empty()) {
            cached_.reset();
            return Plan{};
        }
        if (!grid.side || !grid.columns || !grid.rows || grid.columns>4 || grid.rows>4 ||
            grid.side>4096/std::max(grid.columns,grid.rows) || maps.size()>grid.columns*grid.rows)
            return fail("Invalid 3D shadow grid");
        if (cached_ && grid_==grid && std::ranges::equal(maps,projections_,{},&ShadowProjection::key,&ShadowProjection::key) &&
            std::ranges::equal(casters,casters_,[&](const Caster& c,const Caster::Key& key) {
                return c.matches(key,*cached_);
            })) return cached_;

        auto plan=std::make_shared<ShadowPlan>();
        plan->id=cached_?cached_->id:nextVersion();
        if (!plan->id) return fail("Missing shadow atlas resource version");
        plan->side=grid.side;
        plan->columns=grid.columns;
        plan->rows=grid.rows;
        plan->tiles.resize(maps.size());
        // Casters are grouped by asset version. Walk the prior model table
        // once to avoid revalidating unchanged geometry on moving frames.
        std::size_t previous{};
        const auto known=cached_?std::span(cached_->models):std::span<const Asset<Model>>{};
        views_.clear();
        // Invalidate the quick lookup until this plan succeeds. Cached tile
        // versions remain available even if validation fails halfway through.
        projections_.clear();
        casters_.clear();
        casters_.reserve(casters.size());
        for (auto map:maps) views_.emplace_back(map);
        for (const auto& caster:casters) {
            if (!caster.model || !*caster.model || !caster.model->handle())
                return fail("Missing 3D shadow caster resource");
            const auto& asset=*caster.model;
            unsigned mask=UINT32_MAX;
            unsigned skin{};
            if (caster.skin) {
                const auto& draw=*caster.skin;
                if (!draw.skin || !*draw.skin || !(*draw.skin)->skinJoints ||
                    draw.words.size()!=12*(*draw.skin)->skinJoints)
                    return fail("Invalid shadow skin");
                auto& palette=plan->skins.emplace_back();
                palette.stream=*draw.skin;
                palette.rows.resize(draw.words.size());
                std::memcpy(palette.rows.data(),draw.words.data(),draw.words.size_bytes());
                skin=unsigned(plan->skins.size());
            }
            for (std::size_t i=0;i<maps.size();++i) {
                if (!views_[i].intersects(caster)) continue;
                if (mask==UINT32_MAX) {
                    mask=0;
                    if (const auto* q=caster.masked) {
                        if (!q->texture || !*q->texture || !q->texture->handle())
                            return fail("Missing shadow alpha mask texture");
                        if (plan->masks.empty() || !caster.matchesMask(plan->masks.back()))
                            plan->masks.push_back({*q->texture,q->filter,q->uv,{q->color[3],caster.cutoff}});
                        mask=unsigned(plan->masks.size());
                    }
                }
                if (plan->models.empty() || plan->models.back().handle()!=asset.handle()) {
                    while (previous<known.size() && known[previous].handle()<asset.handle()) ++previous;
                    if ((previous==known.size() || known[previous].handle()!=asset.handle()) &&
                        (asset->indices.size()%3 || std::ranges::any_of(asset->indices,[&](auto j){return j>=asset->vertices.size();})))
                        return fail("Invalid triangle in 3D shadow caster");
                    plan->models.push_back(asset);
                }
                auto draw=views_[i].draw(unsigned(plan->models.size()-1),caster.pose);
                draw.mask=mask;
                draw.skin=skin;
                plan->tiles[i].draws.push_back(draw);
            }
            casters_.push_back(caster.key(mask,skin));
        }
        for (std::size_t i=0;i<maps.size();++i) {
            auto& tile=plan->tiles[i];
            auto equivalent=[&](const ShadowDraw& a,const ShadowDraw& b) {
                return plan->models[a.modelIndex].handle()==cached_->models[b.modelIndex].handle() &&
                       (a.skin && b.skin ? plan->skins[a.skin-1]==cached_->skins[b.skin-1] : a.skin==b.skin) &&
                       a.rowX==b.rowX && a.rowY==b.rowY && a.rowW==b.rowW && a.rowDepth==b.rowDepth &&
                       (a.mask && b.mask ? plan->masks[a.mask-1]==cached_->masks[b.mask-1] : a.mask==b.mask);
            };
            // A caster leaving the view must also invalidate the old tile.
            if (cached_ && grid_==grid && i<cached_->tiles.size() &&
                std::ranges::equal(tile.draws,cached_->tiles[i].draws,equivalent))
                tile.version=cached_->tiles[i].version;
            else tile.version=nextVersion();
            if (!tile.version) return fail("Missing shadow tile resource version");
        }
        cached_=std::move(plan);
        grid_=grid;
        projections_.assign(maps.begin(),maps.end());
        return cached_;
    }
};
}
