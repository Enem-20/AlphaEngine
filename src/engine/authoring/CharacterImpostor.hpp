#pragma once

#include <Alpha/Engine/Authoring/AnimationSource.hpp>
#include <Alpha/Engine/Authoring/ImageDecode.hpp>
#include <array>
#include <limits>

namespace Alpha::Engine::Authoring {

// Orthographic views of the bind pose. Both AlphaTool and live preview use
// these exact RGBA pixels. The atlas is a regular texture on every backend.
class CharacterImpostor {
    using Atlas = Animation::CharacterAtlas;
    struct Projected { float x, y, z, u, v; };
    struct Surface {
        std::vector<ModelVertex> vertices;
        std::span<const std::uint32_t> indices;
        DecodedImage image;
        std::array<float,4> tint;
    };

    static float edge(Projected a, Projected b, float x, float y) {
        return (x-a.x)*(b.y-a.y)-(y-a.y)*(b.x-a.x);
    }
    static std::array<std::uint8_t,4> sample(const Surface& surface,float u,float v) {
        const auto& image=surface.image;
        auto texel=[](float t,unsigned n) {
            if (t < 0 || t > 1) t-=std::floor(t);
            return std::min(unsigned(t*n),n-1);
        };
        const auto* pixel=image.pixels ? image.sample(texel(u,image.width),texel(v,image.height)) : nullptr;
        std::array<std::uint8_t,4> result;
        for (unsigned i=0;i<4;++i)
            result[i]=std::uint8_t((pixel ? pixel[i] : 255)*surface.tint[i]+.5f);
        return result;
    }
    bool rasterize(const std::vector<Surface>& surfaces, unsigned side) {
        width=Atlas::columns*side;
        height=Atlas::rows*side;
        rgba.resize(width*height*4);
        std::vector<float> depth(side*side);
        std::vector<Projected> projected;
        // Dense or malformed layered meshes must not stall asset import.
        std::size_t budget=64u<<20;
        bool visible[Atlas::columns*Atlas::rows]{};
        auto offset=[&](unsigned i,unsigned y) {
            return ((i/Atlas::columns*side+y)*width+i%Atlas::columns*side)*4;
        };
        for (unsigned i=0;i<Atlas::columns*Atlas::rows;++i) {
            const auto direction=Atlas::views[i];
            std::fill(depth.begin(),depth.end(),-std::numeric_limits<float>::infinity());
            for (const auto& surface : surfaces) {
                projected.clear();
                for (const auto& p : surface.vertices)
                    projected.push_back({side*(.5f+(direction.z*p.x-direction.x*p.z)/bounds.width),
                        side*(1-(p.y-bounds.bottom)/bounds.height),direction.x*p.x+direction.z*p.z,p.u,p.v});
                for (std::size_t k=0;k<surface.indices.size();k+=3) {
                    auto a=projected[surface.indices[k]], b=projected[surface.indices[k+1]], c=projected[surface.indices[k+2]];
                    const float area=edge(a,b,c.x,c.y);
                    if (std::abs(area)<1e-7f) continue;
                    const int left=std::max(0,int(std::min({a.x,b.x,c.x})));
                    const int right=std::min(int(side)-1,int(std::max({a.x,b.x,c.x})));
                    const int top=std::max(0,int(std::min({a.y,b.y,c.y})));
                    const int bottom=std::min(int(side)-1,int(std::max({a.y,b.y,c.y})));
                    const unsigned cost=(right-left+1)*(bottom-top+1);
                    if (cost>budget) return false;
                    budget-=cost;
                    for (int y=top;y<=bottom;++y)
                        for (int x=left;x<=right;++x) {
                            const float l=edge(b,c,x+.5f,y+.5f)/area;
                            const float m=edge(c,a,x+.5f,y+.5f)/area;
                            const float n=1-l-m;
                            if (l<0 || m<0 || n<0) continue;
                            const float z=l*a.z+m*b.z+n*c.z;
                            auto& selected=depth[y*side+x];
                            if (z<=selected) continue;
                            auto pixel=sample(surface,l*a.u+m*b.u+n*c.u,l*a.v+m*b.v+n*c.v);
                            if (!pixel[3]) continue;
                            std::copy(pixel.begin(),pixel.end(),rgba.data()+offset(i,y)+x*4);
                            selected=z;
                            visible[i]=true;
                        }
                }
            }
        }
        // A paper-thin mesh may disappear edge-on. Fill only empty cells.
        for (unsigned i=0;i<std::size(visible);++i) if (!visible[i]) {
            unsigned best=i;
            float score=-2;
            for (unsigned j=0;j<std::size(visible);++j) if (visible[j]) {
                float alignment=Animation::motion::dot(Atlas::views[i],Atlas::views[j]);
                if (alignment>score) { score=alignment; best=j; }
            }
            if (best==i) return false;
            for (unsigned y=0;y<side;++y)
                std::copy_n(rgba.data()+offset(best,y),4*side,rgba.data()+offset(i,y));
        }
        return true;
    }

public:
    Atlas bounds;
    unsigned width{},height{};
    std::vector<std::uint8_t> rgba;

    // Decode is injected so thumbnail generation can use cached images.
    static CharacterImpostor bake(const Animation::Asset& asset, std::span<const AnimationPart> parts,
                                  unsigned side, auto&& decode) {
        if (side<8 || side>64 || parts.empty()) return {};
        std::vector<Animation::Pose> pose(asset.bones.size());
        if (!Animation::bind(asset,pose)) return {};
        std::vector<Surface> surfaces;
        float lo=1e16f,hi=-1e16f,radius=0;
        std::map<unsigned,DecodedImage> images;
        std::size_t bytes=AnimationSource::byteBudget;
        for (const auto& part : parts) {
            const auto skin=part.skin();
            auto& s=surfaces.emplace_back();
            s.vertices.resize(skin.vertices.size());
            s.indices=skin.indices;
            std::vector<Animation::Matrix> transforms(skin.joints.size());
            if (!skin.valid(unsigned(pose.size())) || !skin.palette(pose,transforms) ||
                !skin.deform(transforms,s.vertices)) return {};
            for (unsigned i=0;i<4;++i) {
                if (!std::isfinite(part.baseColor[i])) return {};
                s.tint[i]=std::clamp(part.baseColor[i],0.f,1.f);
            }
            if (part.image!=~0u) {
                auto [it,first]=images.try_emplace(part.image);
                if (first) {
                    auto& image=it->second;
                    image=decode(part.image,bytes);
                    if (!image.pixels || !image.width || !image.height ||
                        image.width>bytes/4/image.height) return {};
                    bytes-=4*image.width*image.height;
                }
                s.image=it->second;
            }
            for (auto& v : s.vertices) {
                if (!(std::abs(v.x)<1e16f && std::abs(v.y)<1e16f && std::abs(v.z)<1e16f &&
                      std::abs(v.u)<1e8f && std::abs(v.v)<1e8f)) return {};
                lo=std::min(lo,v.y);
                hi=std::max(hi,v.y);
                radius=std::max(radius,v.x*v.x+v.z*v.z);
            }
        }
        if (!(hi>lo+1.e-8f && radius>1.e-16f)) return {};
        // Leave a transparent one-pixel gutter between adjacent cells.
        const float pad=(hi-lo)/(side-2);
        CharacterImpostor out;
        out.bounds={nullptr,2*std::sqrt(radius)*side/(side-2),hi-lo+2*pad,lo-pad};
        if (!out.rasterize(surfaces,side)) return {};
        return out;
    }

    // Uncompressed BGRA32 is accepted by the existing desktop and fixed packers.
    std::string bitmap() const {
        if (rgba.empty()) return {};
        std::string bytes(54+rgba.size(),'\0');
        auto word=[&](unsigned offset,unsigned value) {
            for (unsigned i=0;i<4;++i) bytes[offset+i]=char(value>>(8*i));
        };
        bytes[0]='B'; bytes[1]='M';
        word(2,unsigned(bytes.size())); word(10,54); word(14,40);
        word(18,width); word(22,height); word(26,1|(32u<<16)); word(34,unsigned(rgba.size()));
        auto* p=bytes.data()+54;
        for (unsigned y=height;y--;)
            for (unsigned x=0;x<width;++x) {
                const auto* pixel=rgba.data()+4*(y*width+x);
                for (auto i : {2,1,0,3}) *p++=char(pixel[i]);
            }
        return bytes;
    }
};
}
