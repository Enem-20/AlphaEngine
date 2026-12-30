#pragma once

#include <Alpha/Engine/Authoring/Terrain.hpp>
#include <Alpha/Contracts/ModelBuffer.hpp>
#include <limits>
#include <span>
#include <Alpha/Contracts/Transform.hpp>

namespace Alpha::Engine::Authoring {
struct TerrainBake {
    struct File {
        std::string path, bytes;
        bool operator==(const File&) const = default;
    };
    struct Tile {
        unsigned x{}, z{}, width{}, depth{};
        unsigned triangles{}, medium{}, distant{}, grass{}, trees{};
    };
    struct Object {
        int id{};
        std::string name, model, medium, distant, material;
        int x{}, y{}, z{};
        unsigned color{};
        bool collision{};
        float radius{};
    };
    std::vector<File> files;
    std::vector<Tile> tiles;
    std::vector<Object> objects;
    unsigned triangles{}, grass{}, trees{}, bytes{};
    float mediumDistance{}, distantDistance{};
    Vec3 center{};
    float extent{};
    struct Plant { float x, z, y, size; };
    static void scatter(const Terrain&,const Tile&,auto emit);
    std::string directory;
    static Result<TerrainBake> build(const Terrain&,std::string_view name);
};

namespace terrain {
using Mesh = model_source::Buffer;
using Tile = TerrainBake::Tile;
using Plant = TerrainBake::Plant;

// Stable independent random channels per grid cell. Neighbour edits, traversal
// order and tile size have no effect on a plant's random seed.
inline float random(unsigned seed,unsigned x,unsigned z,unsigned channel) {
    auto n = seed ^ (x * 0x1b873593u) ^ (z * 0xcc9e2d51u) ^ (channel * 0x9e3779b9u);
    n ^= n>>16;
    n *= 0x7feb352du;
    n ^= n>>15;
    n *= 0x846ca68bu;
    n ^= n>>16;
    return float(n>>8) * (1.f/16777216);
}

struct Frame {
    int x{}, y{}, z{};
    Vec3 relative(float px,float py,float pz) const {
        return {px-x*.01f,py-y*.01f,pz-z*.01f};
    }
    bool valid() const { return std::max({std::abs(x),std::abs(y),std::abs(z)})<=100000; }
};

inline void triangle(Mesh& mesh,unsigned a,unsigned b,unsigned c) {
    mesh.indices.insert(mesh.indices.end(),{a,b,c});
}

class Ground {
    static constexpr unsigned side = 2*Terrain::maxTile+1;
    const Terrain& t;
    const Tile& tile;
    Frame frame;
    Mesh mesh;
    std::array<unsigned, side*side> added{};

    // Cache by coordinates on the half-cell lattice. This also covers
    // transition fans whose centres can fall between two sample points.
    unsigned point(float i,float j) {
        auto& index = added[unsigned(i*2)+unsigned(j*2)*side];
        if (index) return index-1;
        float x=tile.x+i, z=tile.z+j;
        const float dx=(t.height(x-1,z)-t.height(x+1,z))/(x==0 || x==t.cells ? t.pitch : t.pitch*2);
        const float dz=(t.height(x,z-1)-t.height(x,z+1))/(z==0 || z==t.cells ? t.pitch : t.pitch*2);
        const float inv=1/std::sqrt(dx*dx+1+dz*dz);
        auto p=frame.relative(t.originX+x*t.pitch,t.originY+t.height(x,z),t.originZ+z*t.pitch);
        mesh.vertices.push_back({p.x,p.y,p.z,dx*inv,inv,dz*inv,x/t.cells,z/t.cells});
        index=unsigned(mesh.vertices.size());
        return index-1;
    }
    void quad(unsigned x,unsigned z,unsigned w,unsigned d) {
        auto a=point(x,z), b=point(x+w,z), c=point(x,z+d), e=point(x+w,z+d);
        triangle(mesh,a,c,b);
        triangle(mesh,b,c,e);
    }
    unsigned layerAt(unsigned i,unsigned j) const {
        return t.paint[tile.x+i+(tile.z+j)*t.cells];
    }
    bool coarse(unsigned x,unsigned z,unsigned step) const {
        if (x>=tile.width || z>=tile.depth || step==1) return false;
        const unsigned x1=std::min(x+step,tile.width), z1=std::min(z+step,tile.depth);
        if (x1-x==1 || z1-z==1) return false;
        for (auto j=z; j<z1; ++j)
            for (auto i=x; i<x1; ++i)
                if (layerAt(i,j)!=layerAt(x,z)) return false;
        return true;
    }
    // A flat or uniformly sloping tile needs only one fan at long range.
    // The perimeter stays identical to that of a full-resolution neighbour.
    bool planar() const {
        auto h=[&](unsigned i,unsigned j) { return t.height(tile.x+i,tile.z+j); };
        const float start=h(0,0), dx=(h(tile.width,0)-start)/tile.width,
                    dz=(h(0,tile.depth)-start)/tile.depth;
        for (unsigned j=0;j<=tile.depth;++j)
            for (unsigned i=0;i<=tile.width;++i)
                if (std::abs(h(i,j)-(start+i*dx+j*dz))>.001f*t.pitch) return false;
        return true;
    }
    void patch(unsigned x,unsigned z,unsigned w,unsigned d,unsigned step) {
        // Preserve every sample facing a mixed patch or a neighbouring tile.
        // Tiles can therefore switch LOD independently without exposing cracks.
        const bool left=x==0 || !coarse(x-step,z,step);
        const bool right=!coarse(x+step,z,step);
        const bool top=z==0 || !coarse(x,z-step,step);
        const bool bottom=!coarse(x,z+step,step);
        if (!left && !right && !top && !bottom) { quad(x,z,w,d); return; }
        const unsigned center=point(x+w*.5f,z+d*.5f);
        auto previous=point(x,z);
        auto edge=[&](unsigned i,unsigned j) {
            auto next=point(i,j);
            triangle(mesh,center,previous,next);
            previous=next;
        };
        if (left) for (unsigned i=1;i<d;++i) edge(x,z+i);
        edge(x,z+d);
        if (bottom) for (unsigned i=1;i<w;++i) edge(x+i,z+d);
        edge(x+w,z+d);
        if (right) for (unsigned i=1;i<d;++i) edge(x+w,z+d-i);
        edge(x+w,z);
        if (top) for (unsigned i=1;i<w;++i) edge(x+w-i,z);
        edge(x,z);
    }

public:
    Ground(const Terrain& source,const Tile& region,Frame origin):t(source),tile(region),frame(origin) {}
    Mesh build(unsigned layer,unsigned step) {
        const unsigned sideLength=std::max(tile.width,tile.depth);
        if (step==4 && sideLength>step && layerAt(0,0)==layer && coarse(0,0,sideLength) && planar())
            step=sideLength;
        for (unsigned z=0; z<tile.depth; z+=step)
            for (unsigned x=0; x<tile.width; x+=step) {
                const auto w=std::min(step,tile.width-x),d=std::min(step,tile.depth-z);
                if (coarse(x,z,step)) {
                    if (layerAt(x,z)==layer) patch(x,z,w,d,step);
                    continue;
                }
                for (unsigned j=z; j<z+d; ++j)
                    for (unsigned i=x; i<x+w; ++i)
                        if (layerAt(i,j)==layer) quad(i,j,1,1);
            }
        return std::move(mesh);
    }
};

inline Mesh vegetation(const Terrain& terrain,Frame frame,std::span<const Plant> plants,bool tree,unsigned step) {
    Mesh out;
    for (std::size_t i=0;i<plants.size();i+=tree?1:step) {
        const auto& p=plants[i];
        auto center=frame.relative(terrain.originX+p.x*terrain.pitch,terrain.originY+p.y,terrain.originZ+p.z*terrain.pitch);
        auto vertex=[&](float x,float y,float z,float nx,float ny,float nz) {
            out.vertices.push_back({center.x+x*p.size,center.y+y*p.size,center.z+z*p.size,nx,ny,nz,x+.5f,1-y});
            return unsigned(out.vertices.size()-1);
        };
        if (tree) {
            // Separate trunk and crown rings share smooth radial normals.
            auto ring=[&](float height,float radius) {
                unsigned first=vertex(-radius,height,0,-1,0,0);
                vertex(0,height,radius,0,0,1);
                vertex(radius,height,0,1,0,0);
                vertex(0,height,-radius,0,0,-1);
                return first;
            };
            if (step==1) {
                auto base=ring(-.03f,.045f), top=ring(.42f,.035f);
                for (unsigned k=0;k<4;++k) {
                    auto l=(k+1)%4;
                    triangle(out,base+k,base+l,top+k);
                    triangle(out,top+k,base+l,top+l);
                }
            }
            auto crown=ring(step==1?.29f:-.02f,.24f), tip=vertex(0,1,0,0,1,0);
            for (unsigned k=0;k<4;++k) triangle(out,crown+k,crown+(k+1)%4,tip);
            if (step<4) {
                triangle(out,crown,crown+2,crown+1);
                triangle(out,crown,crown+3,crown+2);
            }
        } else {
            auto blade=[&](float x,float z) {
                auto a=vertex(-x,-.05f,-z,0,1,0), b=vertex(x,-.05f,z,0,1,0), c=vertex(.1f,1,.05f,0,1,0);
                triangle(out,a,b,c);
                triangle(out,c,b,a);
            };
            blade(.25f,0);
            if (step!=4) blade(0,.25f);
        }
    }
    return out;
}

class Writer {
    TerrainBake& output;
    Tile& tile;
    Frame frame;
    std::string prefix;

public:
    Writer(TerrainBake& result,Tile& section,Frame center):output(result),tile(section),frame(center),
        prefix(std::to_string(tile.x)+"_"+std::to_string(tile.z)+"_") {}

    Status add(std::string suffix,TerrainLayer layer,bool collision,auto make) {
        auto fine=make(1u);
        if (fine.indices.empty()) return {};
        auto& item=output.objects.emplace_back();
        item.id=int(output.objects.size());
        item.name="Terrain "+prefix+suffix;
        item.x=frame.x;
        item.y=frame.y;
        item.z=frame.z;
        item.color=layer.color;
        item.material=std::move(layer.material);
        item.collision=collision;
        float radius2{};
        const auto path=output.directory+prefix+suffix;
        auto save=[&](const Mesh& m,unsigned& triangles,std::string& file,std::string_view label) -> Status {
            if (m.indices.empty() || m.vertices.empty()) return fail("Empty terrain LOD");
            file=path+std::string(label)+".amesh";
            if (!modelPath(file)) return fail("Generated terrain model path exceeds scene limit");
            for (const auto& p:m.vertices)
                radius2=std::max(radius2,p.x*p.x+p.y*p.y+p.z*p.z);
            auto data=m.encode();
            if (output.bytes+data.size()>64u*1024*1024 || output.files.size()>=16384)
                return fail("Terrain output exceeds 64 MiB or 16384 files. Reduce density or increase Tile");
            output.bytes+=unsigned(data.size());
            output.files.push_back({file,std::move(data)});
            triangles+=unsigned(m.indices.size()/3);
            return {};
        };
        if (auto s=save(fine,tile.triangles,item.model,""); !s) return s;
        auto middle=make(2u);
        auto low=make(4u);
        // A very small edge fragment can already be its minimum representation.
        if (middle.indices.size()>=fine.indices.size()) {
            item.medium=item.model;
            tile.medium+=unsigned(fine.indices.size()/3);
        } else if (auto s=save(middle,tile.medium,item.medium,"_m"); !s) return s;
        if (low.indices.size()>=std::min(fine.indices.size(),middle.indices.size())) {
            item.distant=item.medium;
            tile.distant+=unsigned(std::min(middle.indices.size(),fine.indices.size())/3);
        } else if (auto s=save(low,tile.distant,item.distant,"_d"); !s) return s;
        // Vertices are relative to the exported centimetre-quantized pivot.
        // Include vegetation tips and transition vertices unique to coarse LODs.
        item.radius=std::nextafter(std::sqrt(radius2),std::numeric_limits<float>::infinity());
        return {};
    }
};
} // namespace terrain

inline void TerrainBake::scatter(const Terrain& t,const Tile& region,auto emit) {
    for (unsigned j=region.z; j<region.z+region.depth; ++j)
        for (unsigned i=region.x; i<region.x+region.width; ++i) {
            if (!t.layers[t.paint[j*t.cells+i]].vegetation) continue;
            auto random=[&](unsigned k){return terrain::random(t.seed,i,j,k);};
            for (bool tree : {false,true}) {
                unsigned k=tree?4:0;
                if (random(k)>=(tree?t.trees:t.grass)) continue;
                float x=i+.12f+.76f*random(k+1), z=j+.12f+.76f*random(k+2);
                const float size=(.75f+.5f*random(k+3))*(tree?2.4f:.35f)*std::min(t.pitch,1.5f);
                emit(Plant{x,z,t.height(x,z),size},tree);
            }
        }
}

inline Result<TerrainBake> TerrainBake::build(const Terrain& t,std::string_view name) {
    if (auto s=t.validate(); !s) return fail(s.error());
    if (name.empty() || name.size()>40 || std::ranges::any_of(name,[](unsigned char c){
        return !((c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9') || c=='_' || c=='-');
    })) return fail("Terrain name must contain 1 to 40 letters, digits, dashes or underscores");
    TerrainBake output;
    output.directory="models/terrain/"+std::string(name)+"/";
    output.mediumDistance=t.medium;
    output.distantDistance=t.distant;
    output.extent=t.pitch*t.cells;
    output.center={t.originX+output.extent*.5f,t.originY+t.height(t.cells*.5f,t.cells*.5f),t.originZ+output.extent*.5f};
    auto cm=[](float v){return int(std::round(v*100));};
    for (unsigned j=0;j<t.cells;j+=t.tile)
        for (unsigned i=0;i<t.cells;i+=t.tile) {
            auto& tile=output.tiles.emplace_back(i,j,std::min(t.tile,t.cells-i),std::min(t.tile,t.cells-j));
            const float x=i+tile.width*.5f, z=j+tile.depth*.5f;
            const terrain::Frame frame{cm(t.originX+x*t.pitch),cm(t.originY+t.height(x,z)),cm(t.originZ+z*t.pitch)};
            if (!frame.valid()) return fail("Terrain tile centres must be within -1000 to 1000 scene units");
            terrain::Writer writer(output,tile,frame);
            for (unsigned k=0;k<t.layers.size();++k) {
                auto s=writer.add("ground"+std::to_string(k),t.layers[k],t.collision,[&](unsigned step) {
                    return terrain::Ground(t,tile,frame).build(k,step);
                });
                if (!s) return fail(s.error());
            }
            std::vector<Plant> plants[2];
            scatter(t,tile,[&](Plant p,bool tree){ plants[tree].push_back(p); });
            output.grass+=(tile.grass=unsigned(plants[0].size()));
            output.trees+=(tile.trees=unsigned(plants[1].size()));
            for (bool tree : {false,true}) {
                const std::span<const Plant> set=plants[tree];
                const unsigned capacity=tree?16:40;
                for (unsigned first=0;first<set.size();first+=capacity) {
                    const auto batch=set.subspan(first,std::min(capacity,unsigned(set.size())-first));
                    auto s=writer.add((tree?"trees":"grass")+std::to_string(first/capacity),
                        {"",tree?0x416343u:0x637f38u},false,[&](unsigned step) {
                            return terrain::vegetation(t,frame,batch,tree,step);
                        });
                    if (!s) return fail(s.error());
                }
            }
            output.triangles+=tile.triangles;
        }
    return output;
}
} // namespace Alpha::Engine::Authoring
