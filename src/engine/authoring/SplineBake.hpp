#pragma once

#include <Alpha/Contracts/ModelBuffer.hpp>
#include <Alpha/Engine/Authoring/SplineAsset.hpp>
#include <algorithm>
#include <cstdint>
#include <numbers>

namespace Alpha::Engine::Authoring {
struct SplineBake {
    struct File {
        std::string path, bytes;
        bool operator==(const File&) const = default;
    };
    struct Object {
        std::string name, model, material;
        int x{}, y{}, z{}, ry{};
        unsigned color{};
        bool collision{};
        // Positive full dimensions select a static box on the same model.
        Vec3 box{};
    };
    unsigned id{}, triangles{}, bytes{};
    std::string directory;
    std::vector<File> files;
    std::vector<Object> objects;
    static constexpr unsigned maxObjects = 2048;
    static Result<SplineBake> build(const SplineAsset& asset);

    static std::string prefix(unsigned id) { return "Spline " + std::to_string(id) + "."; }
    static std::string rgb(unsigned color) {
        std::string out = "#000000";
        for (int i = 6; i >= 1; --i, color >>= 4) out[i] = "0123456789abcdef"[color & 15];
        return out;
    }
    static int objectId(std::string_view name, auto taken) {
        unsigned id = 2166136261u;
        for (unsigned char c : name) id = (id ^ c) * 16777619u;
        id &= 0x7fffffffu;
        while (!id || taken(int(id))) id = (id+1) & 0x7fffffffu;
        return int(id);
    }
};

namespace spline {
using Kind = SplineSettings::Kind;
inline Vec3 sub(Vec3 a, Vec3 b) { return {a.x-b.x, a.y-b.y, a.z-b.z}; }
inline Vec3 add(Vec3 a, Vec3 b) { return {a.x+b.x, a.y+b.y, a.z+b.z}; }
inline Vec3 mul(Vec3 a, float t) { return {a.x*t, a.y*t, a.z*t}; }
inline Vec3 cross(Vec3 a, Vec3 b) { return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x}; }
inline float dot(Vec3 a, Vec3 b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
inline float length(Vec3 v) { return std::sqrt(dot(v,v)); }
inline Vec3 horizontal(Vec3 v) {
    v.y = 0;
    const float n = length(v);
    return n > .00001f ? mul(v,1/n) : Vec3{};
}
inline bool inBounds(Vec3 p) {
    return std::abs(p.x)<=1000 && std::abs(p.y)<=1000 && std::abs(p.z)<=1000;
}

// Distance table lives exclusively on the authoring host. Keep knots even on
// short segments, so sampling by distance never cuts a polyline corner.
class Track {
    struct Sample { Vec3 point; double distance; };
    std::vector<Sample> samples;
public:
    double length() const { return samples.back().distance; }
    Status build(Spline3D path, float step) {
        samples.push_back({path.points.front(),0});
        const auto n = path.segments();
        for (unsigned i=0; i<n; ++i) {
            const auto p = path.points[i], q = path.points[i+1==path.points.size() ? 0 : i+1];
            const auto chord = spline::length(sub(q,p));
            // Straight intervals already have exact distance and heading.
            // Subdividing them can cut through the miter at the next bend.
            auto count=path.smooth && n>1 ? std::max(1u,unsigned(std::ceil(chord/step))) : 1u;
            if (path.smooth && n>1 && count<12) {
                // Straight spans need no extra tessellation. Two interior
                // samples also detect an S-bend with a straight midpoint.
                const auto axis=mul(sub(q,p),1/chord);
                float bend=0;
                for (float t : {.25f,.75f})
                    bend=std::max(bend,spline::length(cross(axis,sub(path.position((i+t)/n),p))));
                count=std::max(count,std::min(12u,unsigned(std::ceil(std::sqrt(bend/.02f)))));
            }
            if (count + samples.size() > 16384) return fail("Too many samples. Increase spline spacing");
            for (unsigned j=1; j<=count; ++j) {
                auto point = j==count ? q : path.position((i+float(j)/count)/n);
                if (!inBounds(point)) return fail("Spline leaves scene bounds");
                auto delta = sub(point,samples.back().point);
                if (!(delta.x*delta.x + delta.z*delta.z > 1.e-10f)) return fail("Vertical or coincident spline section");
                samples.push_back({point,length()+spline::length(delta)});
            }
        }
        return {};
    }
    struct Frame {
        Vec3 center, right;
        Vec3 point(float offset, float height) const {
            auto p = add(center,mul(right,offset));
            p.y += height;
            return p;
        }
    };
    // Bisect each bend so adjacent strips share both edge coordinates. Reject
    // cusps instead of letting a miter extend arbitrarily far outside the path.
    Result<std::vector<Frame>> frames(bool closed) const {
        std::vector<Frame> out;
        out.reserve(samples.size());
        const auto last = samples.size()-1;
        for (std::size_t i=0; i<samples.size(); ++i) {
            const auto point = samples[i].point;
            const auto prev = samples[i ? i-1 : closed ? last-1 : 0].point;
            const auto next = samples[i<last ? i+1 : closed ? 1 : last].point;
            auto a = horizontal(sub(point,prev)), b = horizontal(sub(next,point));
            if (!closed && !i) a = b;
            if (!closed && i==last) b = a;
            const float divisor = 1 + dot(a,b);
            if (divisor < .05f) return fail("Spline turns too sharply. Move the adjacent points apart");
            out.push_back({point,{(a.z+b.z)/divisor,0,-(a.x+b.x)/divisor}});
        }
        return out;
    }
    Status place(float spacing, bool closed, bool fitEnds, auto emit) const {
        const auto intervals = length()/spacing;
        if (intervals > SplineBake::maxObjects*2) return fail("Too many placements. Increase spline spacing");
        const auto spans=std::max(1u,unsigned(std::ceil(intervals-1.e-6)));
        const auto count = closed ? spans : fitEnds ? spans+1 : 1u+unsigned(std::floor(intervals+1.e-6));
        const double step = closed || fitEnds ? length()/spans : spacing;
        std::size_t i = 1;
        for (unsigned k=0; k<count; ++k) {
            const double d = std::min(length(), k*step);
            while (i+1 < samples.size() && samples[i].distance <= d) ++i;
            const auto& a = samples[i-1];
            const auto& b = samples[i];
            const auto chord = sub(b.point,a.point);
            const auto t = float((d-a.distance)/(b.distance-a.distance));
            const auto forward = horizontal(chord);
            if (auto s = emit(Frame{add(a.point,mul(chord,t)),{forward.z,0,-forward.x}},i,t); !s) return s;
        }
        return {};
    }
};

// Chunk at complete quad boundaries. Each AMO1 is small enough for the fixed
// mesh path and has a local centimetre-quantized origin.
class Writer {
    SplineBake& result;
    const SplineSettings& settings;
    model_source::Buffer mesh;
    bool invalid{};
    static constexpr unsigned vertexLimit = 256;
    static constexpr int cm(float v) { return int(std::round(v*100)); }

    Status object(Vec3 p, int yaw, std::string model) {
        if (!inBounds(p)) return fail("Generated object exceeds scene bounds");
        if (result.objects.size() >= SplineBake::maxObjects) return fail("Too many generated spline objects");
        result.objects.push_back({SplineBake::prefix(result.id)+std::to_string(result.objects.size()),
            std::move(model), settings.material, cm(p.x), cm(p.y), cm(p.z), yaw, settings.color, settings.collision});
        return {};
    }
    Status flush(Vec3 box = {}) {
        if (invalid) return fail("Degenerate spline geometry. Reduce width or adjust control points");
        if (mesh.vertices.empty()) return {};
        auto path = result.directory+std::to_string(result.files.size())+".amesh";
        if (!modelPath(path)) return fail("Invalid generated spline model path");
        Vec3 center{};
        for (auto v : mesh.vertices) center = add(center,{v.x,v.y,v.z});
        center=mul(center,1.f/mesh.vertices.size());
        if (box.y) center.y=mesh.vertices.front().y-box.y*.5f;
        if (auto s=object(center,0,path); !s) return s;
        result.objects.back().box=box;
        const auto& origin=result.objects.back();
        for (auto& v : mesh.vertices) {
            v.x-=origin.x*.01f;
            v.y-=origin.y*.01f;
            v.z-=origin.z*.01f;
        }
        auto bytes=mesh.encode();
        result.triangles+=unsigned(mesh.indices.size()/3);
        result.bytes+=unsigned(bytes.size());
        result.files.push_back({std::move(path),std::move(bytes)});
        mesh.vertices.clear();
        mesh.indices.clear();
        return {};
    }
    // A level strip parallel to a scene axis has an exact rectangular
    // footprint and can use one static body for the whole surface.
    static Vec3 straightStrip(std::span<const Track::Frame> frames) {
        const Vec3 start=frames.front().center, end=frames.back().center;
        const auto d=sub(end,start);
        if (d.y || (d.x && d.z) || (!d.x && !d.z)) return {};
        for (std::size_t i=1; i<frames.size(); ++i) {
            auto step=sub(frames[i].center,frames[i-1].center);
            if (step.y || (d.x ? step.z : step.x) || dot(step,d)<=0) return {};
        }
        return d;
    }
    void quad(Vec3 a, Vec3 b, Vec3 c, Vec3 d) {
        auto first=cross(sub(b,a),sub(c,a)), second=cross(sub(c,a),sub(d,a));
        const auto v=add(first,second);
        const auto norm=length(v);
        if (!(norm>1.e-9f && dot(first,second)>0)) { invalid=true; return; }
        const auto normal=mul(v,1/norm);
        auto point=[&](Vec3 p,float u,float t) {
            mesh.vertices.push_back({p.x,p.y,p.z,normal.x,normal.y,normal.z,u,t});
        };
        const auto i=unsigned(mesh.vertices.size());
        point(a,0,0); point(b,0,1); point(c,1,1); point(d,1,0);
        mesh.indices.insert(mesh.indices.end(),{i,i+1,i+2,i,i+2,i+3});
    }
    Status beam(Track::Frame a, Track::Frame b, float offset, float width,
                float top, float depth, bool start, bool end) {
        const unsigned needed=depth>0 ? 16u+4u*unsigned(start)+4u*unsigned(end) : 4u;
        if (mesh.vertices.size()+needed > vertexLimit)
            if (auto s=flush(); !s) return s;
        const float l=offset-width*.5f, r=offset+width*.5f;
        const auto al=a.point(l,top), ar=a.point(r,top), bl=b.point(l,top), br=b.point(r,top);
        if (cross(sub(bl,al),sub(br,al)).y<=0 || cross(sub(br,al),sub(ar,al)).y<=0)
            return fail("Spline section folds over itself. Reduce width or soften this bend");
        quad(al,bl,br,ar);
        if (depth>0) {
            const auto u=a.point(l,top-depth), v=a.point(r,top-depth);
            const auto w=b.point(l,top-depth), x=b.point(r,top-depth);
            quad(u,v,x,w);
            quad(al,u,w,bl);
            quad(ar,br,x,v);
            if (start) quad(al,ar,v,u);
            if (end) quad(bl,w,x,br);
        }
        return {};
    }
    Status posts(const Track& track, bool closed, float offset, float width,
                 std::span<const Track::Frame> frames, std::string* shared) {
        return track.place(settings.spacing,closed,true,[&](Track::Frame station,std::size_t i,float t) -> Status {
            // Follow the actual joined side edges at bends, including the
            // miter, rather than offsetting along only the following span.
            const auto a=frames[i-1].point(offset,0), b=frames[i].point(offset,0);
            auto center=add(a,mul(sub(b,a),t));
            Vec3 step{-station.right.z*width*.5f,0,station.right.x*width*.5f};
            const Vec3 box{width,settings.height,width};
            if (shared && !shared->empty()) {
                center.y+=settings.height*.5f;
                if (auto s=object(center,0,*shared); !s) return s;
                result.objects.back().box=box;
                result.triangles+=12; // Six quads per instance, one stored mesh.
                return {};
            }
            if (auto s=beam({sub(center,step),station.right},{add(center,step),station.right},
                           0,width,settings.height,settings.height,true,true); !s) return s;
            if (shared) {
                if (auto s=flush(box); !s) return s;
                *shared=result.objects.back().model;
            }
            return {};
        });
    }

public:
    Writer(SplineBake& bake,const SplineSettings& config) : result(bake),settings(config) {}
    Status sweep(const Track& track,bool closed) {
        if (settings.kind==Kind::Scatter)
            return track.place(settings.spacing,closed,false,[&](Track::Frame frame,std::size_t,float) {
                const auto heading=std::atan2(frame.right.z,-frame.right.x);
                return object(frame.center,int(std::round(heading*180/std::numbers::pi_v<float>)),settings.model);
            });
        const auto frames=track.frames(closed);
        if (!frames) return fail(frames.error());
        const auto bridge=settings.kind==Kind::Bridge;
        const float w=settings.width, h=settings.height, thickness=settings.thickness;
        const float rail=std::min({thickness,h*.2f,w*.25f,settings.spacing*.5f});
        const float side=(w-rail)*.5f;
        const auto strip=closed ? Vec3{} : straightStrip(*frames);
        const bool straight=strip.x || strip.z;
        const bool boxes=straight && settings.collision;
        for (unsigned i=straight ? unsigned(frames->size()-1) : 1; i<frames->size(); ++i) {
            const auto& a=(*frames)[straight ? 0 : i-1];
            const auto& b=(*frames)[i];
            auto span=[&](float offset,float width,float top,float depth) -> Status {
                if (auto s=beam(a,b,offset,width,top,depth,!closed && (straight || i==1),
                               !closed && i+1==frames->size()); !s) return s;
                if (!boxes) return {};
                const float height=depth ? depth : .02f;
                return flush(strip.x ? Vec3{std::abs(strip.x),height,width} : Vec3{width,height,std::abs(strip.z)});
            };
            if (settings.kind==Kind::Fence) {
                if (auto s=span(0,rail,h,rail); !s) return s;
                if (auto s=span(0,rail,h*.5f,rail); !s) return s;
            } else {
                if (auto s=span(0,w,0,bridge ? thickness : 0); !s) return s;
                if (bridge)
                    for (float offset : {-side,side})
                        if (auto s=span(offset,rail,h,rail); !s) return s;
            }
        }
        std::string sharedPost;
        if (bridge) {
            for (float offset : {-side,side})
                if (auto s=posts(track,closed,offset,rail,*frames,boxes ? &sharedPost : nullptr); !s) return s;
        } else if (settings.kind==Kind::Fence) {
            if (auto s=posts(track,closed,0,rail,*frames,boxes ? &sharedPost : nullptr); !s) return s;
        }
        return flush();
    }
};
} // namespace spline

inline Result<SplineBake> SplineBake::build(const SplineAsset& asset) {
    if (auto status=asset.validate(); !status) return fail(status.error());
    SplineBake output;
    output.id=asset.id;
    if (asset.settings.kind==SplineSettings::Kind::Rail) return output;
    // Address changed geometry under a fresh path so the runtime resource
    // cache cannot display a mesh from an earlier generation.
    auto source=asset.encode();
    if (!source) return fail(source.error());
    std::uint64_t hash=14695981039346656037ull;
    for (unsigned char c:*source) hash=(hash^c)*1099511628211ull;
    output.directory="models/splines/"+std::to_string(asset.id)+"/v1_"+std::to_string(hash)+"/";
    spline::Track track;
    if (auto s=track.build(asset.path(),asset.settings.spacing); !s) return fail(s.error());
    spline::Writer writer(output,asset.settings);
    if (auto s=writer.sweep(track,asset.closed); !s) return fail(s.error());
    return output;
}
} // namespace Alpha::Engine::Authoring
