#include "ModelDiff.hpp"
#include <Alpha/Engine/Authoring/AnimationGLTF.hpp>
#include <Alpha/Engine/Authoring/ModelImport.hpp>
#include <Alpha/Engine/GameFrame.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <numeric>
#include <tuple>
#include <vector>

namespace Editor::Vcs {
namespace {
std::string extension(const std::filesystem::path& file) {
    auto bytes=file.extension().u8string();
    std::string name(bytes.begin(),bytes.end());
    for (char& c : name) if (c>='A' && c<='Z') c=char(c-'A'+'a');
    return name;
}

struct Bounds {
    Vec3 low{1e30f,1e30f,1e30f},high{-1e30f,-1e30f,-1e30f};
    bool add(const ModelVertex& v) {
        if (!(std::abs(v.x)<1e30f && std::abs(v.y)<1e30f && std::abs(v.z)<1e30f) ||
            !std::isfinite(v.nx) || !std::isfinite(v.ny) || !std::isfinite(v.nz) ||
            !std::isfinite(v.u) || !std::isfinite(v.v)) return false;
        low={std::min(low.x,v.x),std::min(low.y,v.y),std::min(low.z,v.z)};
        high={std::max(high.x,v.x),std::max(high.y,v.y),std::max(high.z,v.z)};
        return true;
    }
    bool normalize(auto&& visit) const {
        const auto size=std::hypot(high.x-low.x,high.y-low.y,high.z-low.z);
        if (!(size>0 && std::isfinite(1/size))) return false;
        visit(Vec3{(low.x+high.x)*.5f,(low.y+high.y)*.5f,(low.z+high.z)*.5f},1/size);
        return true;
    }
};

using Triangle=std::array<unsigned,3>;
struct MeshSnapshot {
    std::vector<ModelVertex> vertices;
    std::vector<Triangle> triangles;
    std::vector<unsigned char> vertexChanges,faceChanges;

    Status add(std::span<const ModelVertex> points,std::span<const std::uint32_t> indices,Bounds& bounds) {
        if (points.size()+vertices.size()>1000000 || indices.size()/3+triangles.size()>1000000)
            return fail("3D comparison supports one million vertices and triangles per revision");
        if (points.empty() || indices.empty() || indices.size()%3) return fail("Empty or incomplete triangle mesh");
        for (auto& p : points) if (!bounds.add(p)) return fail("Invalid model vertex");
        unsigned start=unsigned(vertices.size());
        vertices.insert(vertices.end(),points.begin(),points.end());
        for (unsigned i=0;i<indices.size();i+=3) {
            if (std::max({indices[i],indices[i+1],indices[i+2]})>=points.size())
                return fail("Mesh index outside vertex data");
            triangles.push_back({start+indices[i], start+indices[i+1], start+indices[i+2]});
        }
        return {};
    }

    Status decode(const std::string& ext,std::string_view bytes,Bounds& bounds) {
        if (bytes.empty()) return {};
        if (bytes.size()>64u*1024*1024) return fail("3D revision exceeds 64 MiB");
        if (ext==".gltf" || ext==".glb") {
            auto gltf=Authoring::AnimationGLTF::read(bytes);
            if (!gltf) return fail("Expected a self-contained glTF or GLB: "+gltf.error());
            std::vector<Animation::Pose> pose(gltf->asset.bones.size());
            if (!Animation::bind(gltf->asset,pose)) return fail("Invalid model hierarchy");
            for (auto& part : gltf->parts) {
                std::vector<Animation::Matrix> palette(part.joints.size());
                auto skin=part.skin();
                if (!skin.palette(pose,palette) || !skin.deform(palette,part.vertices))
                    return fail("Cannot evaluate the bind pose");
                if (auto s=add(part.vertices,part.indices,bounds);!s) return s;
            }
        } else {
            // The empty source path prevents sidecar and texture lookups in
            // the working tree. A revision must depend only on its own bytes.
            auto data=Authoring::ModelImport::decode({},"snapshot"+ext,bytes,true);
            if (!data) return fail(data.error());
            for (const auto& part : data->parts) {
                if (!part.geometry) return fail("Missing model geometry");
                if (auto s=add(part.geometry->vertices,part.geometry->indices,bounds);!s) return s;
            }
        }
        return triangles.empty() ? Status(fail("The revision contains no faces")) : Status{};
    }
    ModelDiff::Counts counts() const {
        return {unsigned(vertices.size()),unsigned(triangles.size()),
                unsigned(std::ranges::count(vertexChanges,1)),unsigned(std::ranges::count(faceChanges,1))};
    }
};

// Assign shared identities to complete vertex attributes. Identical occurrences
// pair one-for-one. Reordering the index buffer or rotating the three corners
// does not count as an edit. A winding flip remains a visible change.
struct Correspondence {
    std::vector<unsigned> ids[2];

    template<class Key>
    void match(std::vector<unsigned char>& a,std::vector<unsigned char>& b,Key key,bool assign) {
        std::vector<unsigned> order;
        order.reserve(a.size()+b.size());
        for (unsigned i=0;i<a.size();++i) order.push_back(i);
        for (unsigned i=0;i<b.size();++i) order.push_back(unsigned(a.size())+i);
        auto value=[&](unsigned i) { return i<a.size() ? key(0,i) : key(1,i-unsigned(a.size())); };
        std::sort(order.begin(),order.end(),[&](unsigned x,unsigned y){
            const auto lhs=value(x),rhs=value(y);
            return lhs==rhs ? x<y : lhs<rhs;
        });
        for (unsigned i=0;i<order.size();) {
            const auto first=value(order[i]);
            unsigned end=i;
            while (end<order.size() && value(order[end])==first) {
                auto index=order[end++];
                if (assign) {
                    if (index<a.size()) ids[0][index]=i;
                    else ids[1][index-a.size()]=i;
                }
            }
            unsigned other=i;
            while (other<end && order[other]<a.size()) ++other;
            for (unsigned j=0;j<std::min(other-i,end-other);++j) {
                a[order[i+j]]=0;
                b[order[other+j]-a.size()]=0;
            }
            i=end;
        }
    }
    void compare(MeshSnapshot (&s)[2]) {
        for (unsigned i=0;i<2;++i) {
            ids[i].resize(s[i].vertices.size());
            s[i].vertexChanges.assign(s[i].vertices.size(),1);
            s[i].faceChanges.assign(s[i].triangles.size(),1);
        }
        match(s[0].vertexChanges,s[1].vertexChanges,[&](unsigned side,unsigned index) {
            auto& v=s[side].vertices[index];
            return std::tie(v.x,v.y,v.z,v.nx,v.ny,v.nz,v.u,v.v);
        },true);
        match(s[0].faceChanges,s[1].faceChanges,[&](unsigned side,unsigned index) {
            auto corners=s[side].triangles[index];
            for (auto& c : corners) c=ids[side][c];
            auto [a,b,c]=corners;
            return std::min({corners,Triangle{b,c,a},Triangle{c,a,b}});
        },false);
    }
};

unsigned blend(unsigned from,unsigned to,unsigned amount) {
    const unsigned bg=256-amount;
    return (((from&0xff00ff)*bg+(to&0xff00ff)*amount)&0xff00ff00u)>>8 |
           (((from&0xff00)*bg+(to&0xff00)*amount)&0xff0000u)>>8;
}
struct Colors {
    unsigned backdrop,shade,edge,common,oldFace,newFace;
    bool operator==(const Colors&) const = default;
};
struct Camera {
    float yaw{-28},pitch{16},zoom{1},x{},y{};
    bool overlay{},changes{},wire{},points{};
    void fit() { yaw=-28; pitch=16; zoom=1; x=y=0; }
    bool operator==(const Camera&) const = default;
    bool interact(Surface& ui,Box b) {
        Camera old=*this;
        if (auto wheel=ui.zoomSteps(b)) zoom=std::clamp(zoom*std::pow(1.13f,wheel),.2f,24.f);
        if (ui.hover(b)) {
            ui.cursor(b,CursorShape::Hand);
            auto& g=ui.gestures;
            if (g.twice) fit();
            else if (g.held&LeftButton) {
                yaw=std::remainder(yaw+g.relativeX*.4f,360.f);
                pitch=std::remainder(pitch+g.relativeY*.4f,360.f);
            } else if (g.held&(MiddleButton|RightButton)) {
                x=std::clamp(x+g.relativeX/b.w,-1.f,1.f);
                y=std::clamp(y+g.relativeY/b.h,-1.f,1.f);
            }
        }
        return old!=*this;
    }
};

// Orthographic comparison uses one camera and one union bound for both sides.
// Retain the finished image. Changes to unrelated UI do not rebuild geometry.
class Raster {
    struct Vertex { float x{},y{},z{},light{}; };
    std::vector<Vertex> projected_;
    std::vector<float> depth_;
    using Image=std::vector<std::uint32_t>;
    std::shared_ptr<Image> image_;
    std::span<std::uint32_t> color_;
    int width_{},height_{},left_{},right_{};
    unsigned revision_{};
    Camera camera_;
    Colors colors_{};

    void triangle(Vertex a,Vertex b,Vertex c,unsigned color,bool ghost) {
        float x1=b.x-a.x,y1=b.y-a.y,x2=c.x-a.x,y2=c.y-a.y;
        const float det=x1*y2-y1*x2;
        if (std::abs(det)<.01f) return;
        int l=std::max(left_,int(std::floor(std::min({a.x,b.x,c.x}))));
        int r=std::min(right_,int(std::ceil(std::max({a.x,b.x,c.x}))));
        int top=std::max(0,int(std::floor(std::min({a.y,b.y,c.y}))));
        int bottom=std::min(height_,int(std::ceil(std::max({a.y,b.y,c.y}))));
        if (r<=l || bottom<=top) return;
        if (a.light<0 || b.light<0 || c.light<0) {
            auto normal=Animation::motion::unit(Animation::motion::cross(
                {x1,y1,b.z-a.z},{x2,y2,c.z-a.z}));
            a.light=b.light=c.light=std::abs(-normal.x*.42f-normal.y*.55f+normal.z*.72f);
        }
        const float inv=1/det;
        float uWire=0,vWire=0,wWire=0;
        if (camera_.wire) {
            const float k=.78f*std::abs(inv);
            uWire=k*std::hypot(x2,y2);
            vWire=k*std::hypot(x1,y1);
            wWire=k*std::hypot(c.x-b.x,c.y-b.y);
        }
        for (int y=top;y<bottom;++y) {
            float u=((l+.5f-a.x)*y2-(y+.5f-a.y)*x2)*inv;
            float v=((y+.5f-a.y)*x1-(l+.5f-a.x)*y1)*inv;
            for (int x=l;x<r;++x,u+=y2*inv,v-=y1*inv) {
                const float w=1-u-v;
                if (u<0 || v<0 || w<0 || (ghost && ((x+y)&3)>=2)) continue;
                const unsigned offset=unsigned(y*width_+x);
                float z=w*a.z+u*b.z+v*c.z;
                if (z<depth_[offset]) continue;
                depth_[offset]=z;
                auto value=blend(colors_.shade,color,unsigned(90+166*std::min(1.f,w*a.light+u*b.light+v*c.light)));
                if (camera_.wire && (u<uWire || v<vWire || w<wWire)) value=blend(value,colors_.edge,184);
                color_[offset]=value;
            }
        }
    }

    void paint(const MeshSnapshot& mesh,int side) {
        if (mesh.vertices.empty()) return;
        const auto& cam=camera_;
        const unsigned change=side ? colors_.newFace : colors_.oldFace;
        const bool ghost=cam.overlay && !side;
        left_=cam.overlay || !side ? 0 : width_/2;
        right_=cam.overlay || side ? width_ : width_/2;
        const float scale=.91f*std::min(right_-left_,height_)*cam.zoom;
        const float cx=(right_+left_)*.5f+cam.x*width_;
        const float cy=height_*.5f+cam.y*height_;
        const auto view=Animation::Matrix::from({{},{cam.pitch,cam.yaw,0}});
        projected_.resize(mesh.vertices.size());
        for (unsigned i=0;i<mesh.vertices.size();++i) {
            const auto& v=mesh.vertices[i];
            auto p=view.direction({v.x,v.y,v.z});
            auto n=view.direction({v.nx,v.ny,v.nz});
            auto light=Animation::motion::dot(n,n)>.01f ? std::abs(-n.x*.42f+n.y*.55f+n.z*.72f) : -1;
            projected_[i]={cx+p.x*scale,cy-p.y*scale,p.z*scale,light};
        }
        for (unsigned i=0;i<mesh.triangles.size();++i) {
            if (!mesh.faceChanges[i] && (cam.changes || ghost)) continue;
            auto face=mesh.triangles[i];
            triangle(projected_[face[0]],projected_[face[1]],projected_[face[2]],
                     mesh.faceChanges[i] ? change : colors_.common,ghost);
        }
        if (cam.points) for (unsigned i=0;i<projected_.size();++i) {
            if (!mesh.vertexChanges[i]) continue;
            auto v=projected_[i];
            int px=int(v.x),py=int(v.y);
            if (px<left_ || px>=right_ || py<0 || py>=height_ || depth_[py*width_+px]>v.z+2) continue;
            for (int y=std::max(py-3,0);y<std::min(py+4,height_);++y)
                for (int x=std::max(left_,px-3);x<std::min(right_,px+4);++x) {
                    int d=(px-x)*(px-x)+(py-y)*(py-y);
                    if (d<=9) color_[y*width_+x]=d<=4 ? change : colors_.shade;
                }
        }
    }
public:
    void update(Box area,const Camera& camera,const MeshSnapshot (&data)[2],Colors colors) {
        const float ratio=std::min({1.f,1920.f/area.w,1200.f/area.h});
        const int w=std::max(2,int(area.w*ratio)), h=std::max(1,int(area.h*ratio));
        if (w==width_ && h==height_ && camera_==camera && colors==colors_) return;
        width_=w;
        height_=h;
        colors_=colors;
        camera_=camera;
        if (!image_ || image_.use_count()>1) image_=std::make_shared<Image>();
        image_->resize(w*h);
        color_=*image_;
        depth_.assign(w*h,-1.e30f);
        for (int y=0;y<h;++y) {
            auto tint=blend(colors.backdrop,colors.shade,unsigned(160*y/h));
            std::fill_n(color_.begin()+y*w,w,tint);
        }
        paint(data[1],1);
        if (camera.overlay) std::fill(depth_.begin(),depth_.end(),-1.e30f);
        paint(data[0],0);
        if (!camera.overlay)
            for (int y=0;y<h;++y) color_[y*w+w/2]=colors.edge;
        for (auto& rgb : color_)
            rgb=0xff000000u|((rgb&255u)<<16)|(rgb&0xff00u)|(rgb>>16);
        static std::atomic_uint sequence{1};
        do { revision_=sequence.fetch_add(1,std::memory_order_relaxed); } while (!revision_);
    }
    bool show(GameFrame& frame,Box area) const {
        auto page=frame.bind({nullptr,unsigned(width_),unsigned(height_),revision_,
                              reinterpret_cast<const std::uint8_t*>(color_.data())});
        if (!page) return false;
        frame.retain(image_);
        return frame.submitScreenQuad({short(area.x),short(area.y)},
            {short(area.x+area.w),short(area.y+area.h)},0xffffff,
            {0,0,static_cast<unsigned short>(width_),static_cast<unsigned short>(height_)},{.page=*page});
    }
};

std::string label(ModelDiff::Counts data,bool after,bool compact) {
    const char* sign=after ? "+" : "-";
    std::string result=after ? "After" : "Before";
    if (!data.triangles) return result+"    No model";
    result+="    "+std::to_string(data.triangles)+" tris  ("+sign+std::to_string(data.changedTriangles)+")";
    if (!compact)
        result+="    "+std::to_string(data.vertices)+" vertices  ("+sign+std::to_string(data.changedVertices)+")";
    return result;
}
}

struct ModelDiff::View {
    MeshSnapshot meshes[2];
    Stats counts;
    Camera camera;
    Raster raster;
};

ModelDiff::ModelDiff()=default;
ModelDiff::~ModelDiff()=default;
ModelDiff::ModelDiff(ModelDiff&&) noexcept=default;
ModelDiff& ModelDiff::operator=(ModelDiff&&) noexcept=default;
bool ModelDiff::supports(const std::filesystem::path& file) {
    auto ext=extension(file);
    return ext==".obj" || ext==".fbx" || ext==".amesh" || ext==".gltf" || ext==".glb";
}

Status ModelDiff::load(const std::filesystem::path& file,std::string_view a,std::string_view b) {
    if (!supports(file)) return fail("Unsupported 3D comparison format");
    if (a.empty() && b.empty()) return fail("Both model revisions are empty");
    auto next=std::make_unique<View>();
    Bounds bounds;
    auto ext=extension(file);
    if (auto s=next->meshes[0].decode(ext,a,bounds); !s) return fail("Before: "+s.error());
    if (auto s=next->meshes[1].decode(ext,b,bounds); !s) return fail("After: "+s.error());
    Correspondence{}.compare(next->meshes);
    next->counts={next->meshes[0].counts(),next->meshes[1].counts()};
    if (!bounds.normalize([&](Vec3 center,float scale) {
        for (auto& mesh : next->meshes)
            for (auto& p : mesh.vertices) {
                p.x=(p.x-center.x)*scale;
                p.y=(p.y-center.y)*scale;
                p.z=(p.z-center.z)*scale;
            }
    })) return fail("Invalid model bounds");
    view_=std::move(next);
    return {};
}

ModelDiff::Stats ModelDiff::stats() const { return view_ ? view_->counts : Stats{}; }

void ModelDiff::draw(Surface& ui,GameFrame& frame,Box b) {
    if (b.w<300 || b.h<140 || !view_) {
        ui.text(b,view_ ? "Enlarge the comparison" : "No model loaded",Palette::secondary,true);
        return;
    }
    auto& cam=view_->camera;
    int left=b.x+4;
    const int top=b.y+4;
    auto toggle=[&](int width,std::string_view name,bool& flag) {
        if (ui.button({left,top,width,23},name,flag)) flag=!flag;
        left+=width+4;
    };
    ui.fill({b.x,b.y,b.w,31},Palette::panel);
    if (ui.button({left,top,55,23},"Split",!cam.overlay)) cam.overlay=false;
    left+=59;
    if (ui.button({left,top,70,23},"Overlay",cam.overlay)) cam.overlay=true;
    left+=80;
    toggle(80,"Changes",cam.changes);
    if (b.w>=370) toggle(53,"Wire",cam.wire);
    if (b.w>=455) toggle(73,"Vertices",cam.points);
    if (ui.button({b.x+b.w-56,top,52,23},"Fit")) cam.fit();
    if (b.w>=805) ui.text({left+13,top,b.x+b.w-left-76,23},"Drag to orbit    Wheel to zoom    MMB to pan",Palette::secondary);
    bool compact=b.w<810;
    Box area{b.x,b.y+61,b.w,b.h-61};
    cam.interact(ui,area);
    ui.fill({b.x,b.y+31,b.w,30},Palette::section);
    auto stat=[&](int x,bool after) {
        auto data=after ? view_->counts.after : view_->counts.before;
        auto color=after ? Palette::success : Palette::error;
        ui.fill({x+10,b.y+43,8,8},color);
        ui.text({x+25,b.y+35,b.w/2-28,22},label(data,after,compact),Palette::text);
    };
    stat(b.x,false);
    stat(b.x+b.w/2,true);
    view_->raster.update(area,cam,view_->meshes,
        {ui.color(Palette::surface),ui.color(Palette::inset),ui.color(Palette::divider),
         ui.color(Palette::axisZ),ui.color(Palette::error),ui.color(Palette::success)});
    if (!view_->raster.show(frame,ui.absolute(area)))
        ui.text(area,"Model diff texture unavailable",Palette::error,true);
}
} // namespace Editor::Vcs
