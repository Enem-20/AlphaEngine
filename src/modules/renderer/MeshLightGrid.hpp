#pragma once

#include "MeshPbr.hpp"
#include <Alpha/Engine/Lighting3D.hpp>
#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <numeric>

namespace Alpha::Engine::Render::pbr {

// A view-local world-space grid. Snap the bounds outwards, so small camera
// movements and animation inside the occupied volume keep the same texture.
struct LightVolume {
    using Point = std::array<float,3>;
    Point low{}, high{};
    bool empty{true};

    void include(Vec3 center,float radius) {
        const Point p{center.x,center.y,center.z};
        for (unsigned i=0;i<3;++i) {
            const float a=std::floor(p[i]-radius), b=std::ceil(p[i]+radius);
            low[i]=empty?a:std::min(low[i],a);
            high[i]=empty?b:std::max(high[i],b);
        }
        empty=false;
    }
    bool operator==(const LightVolume&) const = default;
};

class LightCells {
    using Cell = std::array<unsigned,3>;
    Cell dimensions_{};
    LightVolume::Point origin_, scale_{};
public:
    LightCells(const LightVolume& box,unsigned resolution) : origin_(box.low) {
        LightVolume::Point size;
        for (unsigned i=0;i<3;++i) size[i]=std::max(1.f,box.high[i]-box.low[i]);
        const float step=*std::ranges::max_element(size)/resolution;
        for (unsigned i=0;i<3;++i) {
            dimensions_[i]=std::clamp(unsigned(std::ceil(size[i]/step)),1u,resolution);
            scale_[i]=dimensions_[i]/size[i];
        }
    }
    unsigned count() const { return dimensions_[0]*dimensions_[1]*dimensions_[2]; }
    void write(LightRecord& header) const {
        header[0]={origin_[0],origin_[1],origin_[2],float(dimensions_[0])};
        header[1]={scale_[0],scale_[1],scale_[2],float(dimensions_[1])};
        header[2]={0,0,0,float(dimensions_[2])};
    }
    // Conservative range bounds cover spot cones too. The fragment shader
    // evaluates the exact attenuation and cone at the receiver.
    void visit(const LightRecord& lamp,auto emit) const {
        Cell first{}, end=dimensions_;
        if (lamp[0][3]!=float(Light3D::Directional)) {
            const float r=1.f/std::sqrt(lamp[1][3]);
            for (unsigned i=0;i<3;++i) {
                const auto center=lamp[0][i]-origin_[i];
                const float lo=(center-r)*scale_[i], hi=(center+r)*scale_[i];
                if (lo>dimensions_[i] || hi<0) return;
                first[i]=unsigned(std::clamp(lo,0.f,float(dimensions_[i]-1)));
                end[i]=unsigned(std::min(hi+1,float(dimensions_[i])));
            }
        }
        for (auto z=first[2];z<end[2];++z)
            for (auto y=first[1];y<end[1];++y)
                for (auto x=first[0];x<end[0];++x)
                    emit(x+dimensions_[0]*(y+dimensions_[1]*z));
    }
};

// One 32-bit word per texel, accessed without filtering on both GL 3.3 and
// Vulkan. The resource and its storage live as long as any captured frame.
class LightTable {
    std::atomic_size_t refs_{1};
    std::vector<std::uint8_t> pixels_;
    Texture texture_;
    static void retain(void* p) noexcept { static_cast<LightTable*>(p)->refs_.fetch_add(1,std::memory_order_relaxed); }
    static void release(void* p) noexcept {
        auto* image=static_cast<LightTable*>(p);
        if (image->refs_.fetch_sub(1,std::memory_order_acq_rel)==1) delete image;
    }
    explicit LightTable(unsigned words) {
        const unsigned width=std::min(words,1024u), height=(words+width-1)/width;
        pixels_.resize(width*height*4);
        texture_={width,height,pixels_};
    }
    void write(unsigned i,std::uint32_t value) {
        for (unsigned b=0;b<4;++b) pixels_[i*4+b]=std::uint8_t(value>>(8*b));
    }
public:
    static constexpr unsigned capacity=1024*4096, stride=sizeof(LightRecord)/sizeof(float);
    static Result<Asset<Texture>> build(std::uint64_t version,const LightCells& cells,std::span<const LightRecord> lamps) {
        // Count then fill the contiguous index lists, without an allocation per cell.
        std::vector<unsigned> offsets(cells.count()+1);
        offsets.front()=unsigned(offsets.size());
        for (const auto& lamp:lamps) cells.visit(lamp,[&](auto cell){++offsets[cell+1];});
        std::partial_sum(offsets.begin(),offsets.end(),offsets.begin());
        unsigned cursor=offsets.back();
        auto* image=new LightTable(cursor+unsigned(lamps.size())*stride);
        for (unsigned i=0;i<offsets.size();++i) image->write(i,offsets[i]);
        for (const auto& lamp:lamps) {
            cells.visit(lamp,[&](auto cell){image->write(offsets[cell]++,cursor);});
            for (const auto& row:lamp)
                for (auto value:row) image->write(cursor++,std::bit_cast<std::uint32_t>(value));
        }
        return Asset<Texture>::take({Texture::assetType,sizeof(Texture),alignof(Texture),&image->texture_,
                                     version,image,retain,release});
    }
};

class LightGrid {
    LightVolume volume_;
    std::vector<LightRecord> records_;
    Asset<Texture> cached_;
public:
    Result<Asset<Texture>> prepare(const Host& host,const LightVolume& volume,
                                   std::span<const LightRecord> lamps,LightRecord& header) {
        // Bound even the worst case (all lights overlap all cells). Coarsen
        // before dropping any light or exceeding the portable texture budget.
        unsigned resolution=12;
        while (resolution>1) {
            const auto n=resolution*resolution*resolution;
            if (lamps.size()<=(LightTable::capacity-n-1)/(LightTable::stride+n)) break;
            resolution/=2;
        }
        if (volume.empty || lamps.size()>(LightTable::capacity-2)/(LightTable::stride+1))
            return fail("Invalid or oversized 3D light grid");
        const LightCells cells(volume,resolution);
        cells.write(header);
        if (cached_ && volume==volume_ && std::ranges::equal(lamps,records_)) return cached_;
        const auto version=host.nextResourceVersion?host.nextResourceVersion(host.context):0;
        if (!version) return fail("Missing light grid resource version");
        auto image=LightTable::build(version,cells,lamps);
        if (!image) return std::unexpected(image.error());
        records_.assign(lamps.begin(),lamps.end());
        volume_=volume;
        cached_=std::move(*image);
        return cached_;
    }
};

}
