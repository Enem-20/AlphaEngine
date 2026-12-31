#pragma once

#include "MeshBounds.hpp"
#include "MeshPbrPass.hpp"
#include <Alpha/Engine/Lighting3D.hpp>
#include <Alpha/Engine/Camera3D.hpp>
#include <Alpha/Contracts/Material.hpp>
#include <algorithm>
#include <vector>

namespace Alpha::Engine::Render {

// Workers gather only authored inputs. After the barrier the lighting pass is
// immutable so geometry batches can be projected in parallel.
class MeshLighting {
    template<class T>
    struct Source { Transform pose; T value; unsigned mask; std::uint64_t id; };
    using Lamp = Source<Light3D>;
    using Probe = Source<ReflectionProbe3D>;
    struct Finish { std::uint64_t id; Surface3D material; };
    struct alignas(64) Inputs {
        std::vector<Lamp> lamps;
        std::vector<Probe> probes;
        std::vector<Finish> surfaces;
    };
    std::vector<Inputs> inputs_;
    // A worker may receive a different shard every frame. Stable ordering
    // makes shadow budgets, light indices and texture versions deterministic.
    struct Sources {
        std::vector<const Lamp*> lamps;
        std::vector<const Probe*> probes;
        void gather(std::span<const Inputs> bins) {
            lamps.clear();
            probes.clear();
            for (const auto& bin:bins) {
                for (const auto& light:bin.lamps) lamps.push_back(&light);
                for (const auto& probe:bin.probes) probes.push_back(&probe);
            }
            std::ranges::sort(lamps,{},&Lamp::id);
            std::ranges::sort(probes,{},&Probe::id);
        }
    } sources_;
    struct Pass {
        unsigned mask;
        Lighting3D lights;
    };
    std::vector<Pass> passes_;
    std::vector<unsigned> slots_;
    unsigned used_{};
    bool enabled_{}, advanced_{}, hasCutouts_{};
    std::vector<pbr::Pass> advancedPasses_;
    pbr::Programs programs_;
    pbr::BakedView baked_;

    const Surface3D& surface(unsigned worker,std::uint64_t id) const {
        static constexpr Surface3D fallback{};
        const auto& list=inputs_[worker].surfaces;
        auto it=std::ranges::lower_bound(list,id,{},&Finish::id);
        return it==list.end() || it->id!=id ? fallback : it->material;
    }
public:
    explicit MeshLighting(unsigned workers) : inputs_(workers) {}
    void clear() {
        for (auto& bin:inputs_) {
            bin.lamps.clear();
            bin.probes.clear();
            bin.surfaces.clear();
        }
        used_=0;
        enabled_=false;
        hasCutouts_=false;
        if (!advanced_) {
            advancedPasses_.clear();
            if (baked_) baked_={};
        }
        else for (auto& pass:advancedPasses_) pass.clear();
        advanced_=false;
    }

    void collect(unsigned worker,const auto& object,bool geometry) {
        const auto reader=object.components;
        if (!reader.find || !reader.count) return;
        // A standalone mesh already accounts for the only component.
        if (geometry && reader.count==1) return;
        auto read = [&]<class T>() {return static_cast<const T*>(reader.find(reader.context,T::type).instance);};
        const auto* lamp=read.template operator()<Light3D>();
        const auto* probe=read.template operator()<ReflectionProbe3D>();
        const auto* mat=geometry ? read.template operator()<Surface3D>() : nullptr;
        if (!lamp && !probe && !mat) return;
        if (auto* layer=object.template get<RenderLayer>(); layer && !layer->visible) return;
        const auto* visibility=object.template get<RenderMask>();
        const unsigned mask=visibility ? visibility->bits : 1;
        if (!mask) return;
        auto& bin=inputs_[worker];
        if (lamp) bin.lamps.push_back({*object.transform,*lamp,mask,object.id});
        if (probe) bin.probes.push_back({*object.transform,*probe,mask,object.id});
        if (mat) bin.surfaces.push_back({object.id,*mat});
    }

    bool hasShadowSources() const {
        return std::ranges::any_of(inputs_, [](const auto& bin) {
            return std::ranges::any_of(bin.lamps, [](const Lamp& lamp) { return lamp.value.shadows; });
        });
    }

    Status prepare(unsigned count,auto cameraMask,auto forEachMesh,bool perPixel=false) {
        enabled_=std::ranges::any_of(inputs_,[](const auto& b) {
            return !b.lamps.empty() || !b.probes.empty() || !b.surfaces.empty();
        });
        if (!enabled_) return {};
        for (auto& bin:inputs_) {
            for (auto& f:bin.surfaces) {
                if (!f.material.valid()) return fail("Invalid Surface3D");
                hasCutouts_|=perPixel && f.material.alphaCutoff;
            }
            std::ranges::sort(bin.surfaces,{},&Finish::id);
        }
        slots_.resize(std::max(count,1u));
        for (unsigned slot=0;slot<slots_.size();++slot) {
            const unsigned mask=cameraMask(slot);
            unsigned pass=0;
            while (pass<used_ && passes_[pass].mask!=mask) ++pass;
            slots_[slot]=pass;
            if (pass<used_) continue;
            if (used_==passes_.size()) passes_.emplace_back();
            auto& data=passes_[used_++];
            auto& lights=data.lights;
            lights.clear();
            data.mask=mask;
            if (perPixel) continue; // The per-view PBR pass builds and validates its own light set.
            for (auto& bin:inputs_) {
                for (auto& l:bin.lamps)
                    if ((mask&l.mask) && !lights.add(l.pose,l.value)) return fail("Invalid Light3D");
                for (auto& p:bin.probes)
                    if ((mask&p.mask) && !lights.add(p.pose,p.value)) return fail("Invalid ReflectionProbe3D");
            }
            if (!lights.castsShadows()) continue;
            bool valid=true;
            forEachMesh([&](unsigned worker,const Quad& item,const Transform& pose,const MeshBounds& box) {
                if ((item.visibility&mask) && surface(worker,item.id).castShadows)
                    valid &= lights.occluder(unsigned(item.id),pose,box.half(),box.center());
            });
            if (!valid) return fail("Invalid 3D shadow bounds");
            lights.prepareShadows();
        }
        return {};
    }

    // The caller supplies the post-material quads and stable model data. Existing
    // custom shader receivers keep their own program and can still cast shadows.
    [[nodiscard]] Status finish(Snapshot& scene,const Host& host,const RenderQuality& quality,auto forEachMesh,
                                const BakedLighting3D* bake=nullptr) {
        if (!quality.advanced() || (!enabled_ && quality.environment.empty() && !bake)) return {};
        if (!quality.valid()) return fail("Invalid RenderQuality for 3D lighting");
        advanced_=true;
        unsigned count{};
        forEachMesh([&](unsigned worker,Quad& quad,const Transform& pose,const MeshBounds& bounds,
                        const Model&,Vec3 eye) {
            if (!quad.world()) return;
            if (enabled_ && !(passes_[slots_[quad.pass]].mask & quad.visibility)) return;
            count=std::max(count,quad.pass+1);
            if (advancedPasses_.size()<count) advancedPasses_.resize(count);
            advancedPasses_[quad.pass].record(quad,pose,bounds,eye,surface(worker,quad.id));
        });
        advancedPasses_.resize(count);
        if (!count) return {};
        pbr::Environment environment;
        if (auto status=environment.load(host.resources(),quality); !status) return status;
        const auto nextVersion = [&host] {
            return host.nextResourceVersion ? host.nextResourceVersion(host.context) : 0;
        };
        if (auto status=baked_.prepare(nextVersion,bake); !status) return status;
        sources_.gather(inputs_);
        auto retain = [&scene](std::shared_ptr<ShaderPacket> packet) {
            scene.shaders.push_back(std::move(packet));
        };
        for (unsigned i=0;i<count;++i) {
            auto& pass=advancedPasses_[i];
            if (pass.empty()) continue;
            const auto mask=enabled_?passes_[slots_[i]].mask:~0u;
            if (auto status=pass.publish(nextVersion,quality,environment,sources_,mask,programs_,baked_,retain); !status)
                return status;
        }
        return {};
    }

    bool enabled() const { return enabled_; }
    bool solid(unsigned worker,std::uint64_t id) const {
        return !hasCutouts_ || !surface(worker,id).alphaCutoff;
    }
    void apply(unsigned worker,Quad& quad,const Transform& pose,Vec3 eye,
               const MeshBounds& bounds,std::array<float,8>& samples) const {
        const auto& lights=passes_[slots_[quad.pass]].lights;
        const auto& mat=surface(worker,quad.id);
        if (!lights.active() && !mat.baked && !mat.emissive) return;
        const auto shade=lights.shade(unsigned(quad.id),pose,eye,mat);
        const auto base=light3d::pack({quad.color[0],quad.color[1],quad.color[2]});
        // Each sampled face is in model space. Negative scales flip the
        // corresponding world normal. Shader inputs remain valid across swaps.
        const Levels::Basis basis(pose.rotation);
        const auto centre=light3d::add(pose.position,basis.world(light3d::mul(bounds.center(),pose.scale)));
        const auto half=bounds.half();
        auto axis=[&](unsigned offset,Vec3 direction,float scale,float radius) {
            if (scale<0) direction=light3d::mul(direction,-1);
            const auto delta=light3d::mul(direction,std::abs(scale)*radius);
            samples[offset]=float(shade.sample(light3d::add(centre,delta),direction,base));
            samples[offset+1]=float(shade.sample(light3d::sub(centre,delta),light3d::mul(direction,-1),base));
        };
        axis(0,basis.right,pose.scale.x,half.x);
        axis(2,basis.up,pose.scale.y,half.y);
        axis(4,basis.back,pose.scale.z,half.z);
        samples[6]=1.f;
        samples[7]=0.f;
        quad.mesh->irradiance=&samples;
        // Programs with a custom vertex stage retain the original tint contract.
        const auto rgb=light3d::rgb(unsigned(samples[4]));
        quad.color[0]=rgb.x;
        quad.color[1]=rgb.y;
        quad.color[2]=rgb.z;
    }
};

}
