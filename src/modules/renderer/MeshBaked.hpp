#pragma once

#include "MeshLightSet.hpp"
#include <Alpha/Engine/BakedLighting3D.hpp>
#include <atomic>

namespace Alpha::Engine::Render::pbr {

// One immutable upload per bake, shared across cameras. A retained ShaderDraw
// may still refer to the old pixels after the game has published a new field.
class BakedView {
    struct Upload {
        std::atomic_size_t refs{1};
        std::shared_ptr<const LightField3D> field;
        Texture image;
        static void retain(void* p) noexcept {
            static_cast<Upload*>(p)->refs.fetch_add(1,std::memory_order_relaxed);
        }
        static void release(void* p) noexcept {
            auto* data=static_cast<Upload*>(p);
            if (data->refs.fetch_sub(1,std::memory_order_acq_rel)==1) delete data;
        }
    };
    std::shared_ptr<const LightField3D> field_;
    Asset<Texture> atlas_;
    float gain_{};

public:
    explicit operator bool() const { return bool(field_); }
    const Asset<Texture>& atlas() const { return atlas_; }

    Status prepare(const auto& nextVersion,const BakedLighting3D* bake) {
        if (!bake || !bake->field || !bake->intensity) {
            field_.reset();
            atlas_={};
            return {};
        }
        if (!(bake->intensity>0 && bake->intensity<=64)) return fail("Invalid BakedLighting3D intensity");
        gain_=bake->intensity;
        if (field_==bake->field) return {};
        const auto image=bake->field->atlas();
        if (!image.pixels.empty()) {
            const auto id=nextVersion();
            if (!id) return fail("Missing lightmap atlas version");
            auto* upload=new Upload{1,bake->field,image};
            auto texture=Asset<Texture>::take({Texture::assetType,sizeof(Texture),alignof(Texture),
                &upload->image,id,upload,Upload::retain,Upload::release});
            if (!texture) return std::unexpected(texture.error());
            atlas_=std::move(*texture);
        } else atlas_={};
        field_=bake->field;
        return {};
    }

    // Use the existing six vec4 slots. RGB describes the map projection or
    // the interpolated probe. The fourth lanes remain available for film data.
    void write(Parameters& p,std::uint64_t id,Vec3 position) const {
        if (const auto* map=field_->find(id)) {
            p.finish[3]=3;
            p.baked[0]=row(map->center);
            p.baked[1]=row(map->u);
            p.baked[2]=row(map->v);
            p.baked[3]={float(map->x),float(map->y),float(field_->resolution()),0};
            p.baked[4]=row(map->normal);
            p.baked[5]={map->range*gain_,0,0,0};
        } else if (!p.finish[3]) {
            LightField3D::Probe sample;
            if (field_->sample(position,sample)) {
                p.finish[3]=2;
                for (unsigned i=0;i<6;++i) p.baked[i]=row(light3d::mul(sample[i],gain_));
            }
        }
    }
};
}
