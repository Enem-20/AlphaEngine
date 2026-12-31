#pragma once

#include <Alpha/Engine/Basis.hpp>
#include <algorithm>
#include <cmath>
#if ALPHA_PS1
#include <Alpha/Engine/GameList.hpp>
#include <bit>
#else
#include <Alpha/Engine/SpatialIndex.hpp>
#include <limits>
#include <vector>
#endif

namespace Alpha::Engine {

namespace light3d {
// Both r*r and 1/(r*r) must fit a normal float. Zero is reserved for directional lights.
constexpr bool validRange(float radius) { return radius >= 1e-18f && radius <= 1e18f; }
}

// Local forward is -Z. Cone angles are half angles in degrees.
struct Light3D {
    static constexpr auto type = "Alpha.Light3D.v1";
    enum Kind : unsigned { Directional, Point, Spot };
    unsigned kind{Directional}, color{0xffffff};
    float intensity{1}, range{10}, innerAngle{20}, outerAngle{35};
    bool shadows{true}, baked{};

    static constexpr void editorChoices(auto choice) {
        choice("kind", 0, "Directional");
        choice("kind", 1, "Point");
        choice("kind", 2, "Spot");
    }

    bool valid() const noexcept {
        return kind <= Spot && color <= 0xffffff && intensity >= 0 && std::isfinite(intensity) &&
            (kind == Directional || light3d::validRange(range)) &&
            (kind != Spot || (innerAngle >= 0 && innerAngle <= outerAngle && outerAngle < 90));
    }
};

struct Surface3D {
#if ALPHA_PS1
    static constexpr auto type = "Alpha.Surface3D.v1";
#else
    static constexpr auto type = "Alpha.Surface3D.v2";
    struct Previous {
        static constexpr auto type = "Alpha.Surface3D.v1";
        float metallic{}, roughness{.5f}, reflection{1}, emissive{};
        bool castShadows{true}, receiveShadows{true};
        unsigned bakePX{}, bakeNX{}, bakePY{}, bakeNY{}, bakePZ{}, bakeNZ{};
        bool baked{};
    };
    static Surface3D upgrade(const Previous& old) noexcept {
        return {old.metallic,old.roughness,old.reflection,old.emissive,old.castShadows,old.receiveShadows,
                old.bakePX,old.bakeNX,old.bakePY,old.bakeNY,old.bakePZ,old.bakeNZ,old.baked};
    }
#endif
    float metallic{}, roughness{.5f}, reflection{1}, emissive{};
    bool castShadows{true}, receiveShadows{true};
    unsigned bakePX{}, bakeNX{}, bakePY{}, bakeNY{}, bakePZ{}, bakeNZ{};
    bool baked{};
#if !ALPHA_PS1
    // RGBA8 threshold for desktop PBR. Fits the existing tail padding.
    unsigned char alphaCutoff{};
#endif

    bool valid() const noexcept {
        return metallic >= 0 && metallic <= 1 && roughness >= 0 && roughness <= 1 &&
               reflection >= 0 && reflection <= 1 && emissive >= 0 && std::isfinite(emissive) &&
               (bakePX | bakeNX | bakePY | bakeNY | bakePZ | bakeNZ) <= 0xffffff;
    }
};

struct ReflectionProbe3D {
    static constexpr auto type = "Alpha.ReflectionProbe3D.v1";
    unsigned sky{0x92b6e0}, ground{0x282422};
    float range{20}, intensity{1};

    bool valid() const noexcept {
        return sky <= 0xffffff && ground <= 0xffffff && light3d::validRange(range) &&
               intensity >= 0 && std::isfinite(intensity);
    }
};

namespace light3d {
using Levels::Basis;
constexpr Vec3 add(Vec3 a, Vec3 b) { return {a.x+b.x, a.y+b.y, a.z+b.z}; }
constexpr Vec3 sub(Vec3 a, Vec3 b) { return {a.x-b.x, a.y-b.y, a.z-b.z}; }
constexpr Vec3 mul(Vec3 a, Vec3 b) { return {a.x*b.x, a.y*b.y, a.z*b.z}; }
constexpr Vec3 mul(Vec3 a, float b) { return {a.x*b,a.y*b,a.z*b}; }
constexpr Vec3 cross(Vec3 a, Vec3 b) { return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x}; }
inline float dot(Vec3 a, Vec3 b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
inline Vec3 unit(Vec3 a) {
    const float d = dot(a,a);
    if (d == 1.f) return a;
    return d > 1e-16f ? mul(a,1.f/std::sqrt(d)) : Vec3{};
}
inline Vec3 mix(Vec3 a, Vec3 b, float f) { return add(a,mul(sub(b,a),f)); }
inline float sat(float f) { return f > 0 ? std::min(1.f,f) : 0.f; }
inline Vec3 rgb(unsigned c) {
    return {float((c >> 16) & 255)/255, float((c >> 8) & 255)/255, float(c & 255)/255};
}
inline unsigned pack(Vec3 c) {
    auto byte = [](float f) { return unsigned(sat(f)*255+.5f); };
    return (byte(c.x) << 16) | (byte(c.y) << 8) | byte(c.z);
}
inline bool finite(Vec3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
inline Basis axes(Vec3 rotation) {
#if ALPHA_PS1
    if (!rotation.x && !rotation.y && !rotation.z) {
        static const Basis identity({});
        return identity;
    }
#endif
    return Basis(rotation);
}

#if ALPHA_PS1
template<class T, unsigned N> using Storage = GameList<T,N>;
#else
template<class T, unsigned> using Storage = std::vector<T>;
#endif
template<class List, class T>
inline bool append(List& list, T item) {
    if constexpr (requires { list.try_push_back(item); }) return list.try_push_back(item);
    else {
        list.push_back(item);
        return true;
    }
}

struct Ray {
    Vec3 direction;
    float distance;
    Vec3 illumination;
};

struct Source {
    Vec3 at, back, color;
    float inverseRange2{}, cutoff{}, spread{};
    bool spot{}, shadows{}, baked{};

    bool ray(Vec3 p, Ray& ray) const {
        if (!inverseRange2) {
            ray = {back, 1e30f, color};
            return true;
        }
        const Vec3 toLight = sub(at,p);
        const float d2 = dot(toLight,toLight);
        const float fade = 1.f - d2*inverseRange2;
        if (!(fade > 0 && d2 > 1e-12f)) return false;
        const float distance = std::sqrt(d2);
        const auto direction = mul(toLight,1.f/distance);
        float attenuation = fade*fade / (1.f+d2);
        if (spot) {
            const float cosine = dot(direction,back);
            if (cosine < cutoff) return false;
            if (spread > 0) {
                const float t = sat((cosine-cutoff)*spread);
                attenuation *= t*t*(3-2*t);
            }
        }
        ray = {direction,distance,mul(color,attenuation)};
        return true;
    }
};

class Shadows {
    struct Box {
        unsigned id{};
        Vec3 center, half;
#if !ALPHA_PS1
        Basis axes;
        SpatialBounds bounds() const {
            auto extent = [&](float Vec3::*axis) {
                float r = std::abs(axes.right.*axis) * half.x + std::abs(axes.up.*axis) * half.y +
                          std::abs(axes.back.*axis) * half.z;
                // Round outward so grazing rays survive the broad phase.
                return r + 8 * std::numeric_limits<float>::epsilon() * (1 + r + std::abs(center.*axis));
            };
            return SpatialBounds::around(center, {extent(&Vec3::x), extent(&Vec3::y), extent(&Vec3::z)});
        }
        bool sameShape(const Box& other) const {
            auto same = [](Vec3 a, Vec3 b) { return a.x == b.x && a.y == b.y && a.z == b.z; };
            return same(center, other.center) && same(half, other.half) && same(axes.right, other.axes.right) &&
                   same(axes.up, other.axes.up) && same(axes.back, other.axes.back);
        }
#endif
        bool blocks(Vec3 p, const Ray& ray) const {
            auto origin = sub(p,center);
            auto direction = ray.direction;
#if !ALPHA_PS1
            origin = axes.local(origin);
            direction = axes.local(direction);
#else
            // Reject outward rays before the six software divisions in
            // the slab test. All extents are nonnegative IEEE floats.
            auto away = [](float pos, float dir, float extent) {
                const auto p = std::bit_cast<unsigned>(pos);
                const auto d = std::bit_cast<unsigned>(dir);
                return !((p ^ d) & 0x80000000u) && (p & 0x7fffffffu) > std::bit_cast<unsigned>(extent);
            };
            if (away(origin.x,direction.x,half.x) || away(origin.y,direction.y,half.y) ||
                away(origin.z,direction.z,half.z)) return false;
#endif
            float entryDistance = .0001f, exitDistance = ray.distance - .0001f;
            auto slab = [&](float pos, float dir, float extent) {
                if (std::abs(dir) < 1e-8f) return std::abs(pos) <= extent;
                const float a = (-extent-pos)/dir;
                const float b = (extent-pos)/dir;
                entryDistance = std::max(entryDistance, std::min(a,b));
                exitDistance = std::min(exitDistance, std::max(a,b));
                return entryDistance <= exitDistance;
            };
            return slab(origin.x,direction.x,half.x) && slab(origin.y,direction.y,half.y) &&
                   slab(origin.z,direction.z,half.z);
        }
    };
    Storage<Box,16> boxes_;
#if !ALPHA_PS1
    DynamicSpatialStorage index_;
    unsigned used_{};
#endif
public:
#if ALPHA_PS1
    void clear() { boxes_.clear(); }
    void prepare() {}
#else
    // Reuse the previous pass if its geometry is unchanged. Only the newly
    // submitted prefix is live, even before prepare() or after a failed build.
    void clear() { used_ = 0; }
    void prepare() {
        if (used_ < 48 || index_.view().size() == used_) return;
        if (index_.resizeStatic(used_))
            SpatialIndex(index_).build(used_, [&](unsigned i) { return SpatialItem{boxes_[i].bounds(), i}; });
    }
#endif
    bool insert(unsigned id, const Transform& transform, Vec3 half, Vec3 center) {
        if (!finite(transform.position) || !finite(transform.rotation) || !finite(transform.scale) ||
            !finite(half) || !finite(center) || half.x < 0 || half.y < 0 || half.z < 0) return false;
        const auto basis = axes(transform.rotation);
        center = !center.x && !center.y && !center.z
            ? transform.position : add(transform.position, basis.world(mul(transform.scale,center)));
        half = mul(transform.scale,half);
        half = {std::abs(half.x),std::abs(half.y),std::abs(half.z)};
#if ALPHA_PS1
        auto width = [&](float Vec3::*field) {
            return std::abs(basis.right.*field)*half.x + std::abs(basis.up.*field)*half.y +
                   std::abs(basis.back.*field)*half.z;
        };
        return append(boxes_,Box{id,center,{width(&Vec3::x),width(&Vec3::y),width(&Vec3::z)}});
#else
        const Box next{id,center,half,basis};
        if (used_ == boxes_.size()) boxes_.push_back(next);
        else {
            if (used_ < index_.view().size() && !boxes_[used_].sameShape(next)) SpatialIndex(index_).clear();
            boxes_[used_] = next;
        }
        ++used_;
        return true;
#endif
    }
    bool blocked(unsigned id, Vec3 origin, const Ray& ray) const {
#if ALPHA_PS1
        for (const auto& box : boxes_)
            if ((!id || box.id != id) && box.blocks(origin,ray)) return true;
#else
        auto test = [&](unsigned i) {
            const auto& box = boxes_[i];
            return (!id || box.id != id) && box.blocks(origin,ray);
        };
        const auto view = index_.view();
        if (used_ && view.size() == used_) {
            constexpr float m = std::numeric_limits<float>::max();
            return view.queryIf({{-m,-m,-m},{m,m,m}}, SpatialRay(origin, ray.direction, ray.distance), test);
        }
        for (unsigned i = 0; i < used_; ++i)
            if (test(i)) return true;
#endif
        return false;
    }
};

struct Probe {
    Vec3 at, sky, ground;
    float inverseRange2{};

    Vec3 sample(Vec3 position, float cosine, float roughness) const {
        const auto offset = sub(position,at);
        const float fade = 1.f - dot(offset,offset)*inverseRange2;
        if (!(fade > 0)) return {};
        return mul(mix(ground,sky,sat(.5f+.5f*cosine*(1-roughness))),fade*fade);
    }
};

// Direct energy is in units of irradiance / pi. Keep material response independent of visibility.
struct Brdf {
    Vec3 base, f0, normal, view;
    float metallic, roughness;

    Brdf(unsigned color, Vec3 n, Vec3 v, const Surface3D& m) :
        base(rgb(color)), f0(mix({.04f,.04f,.04f},base,m.metallic)), normal(n), view(v),
        metallic(m.metallic), roughness(std::max(m.roughness,.08f)) {}

    Vec3 fresnel(float cosine) const {
        const float k = 1-sat(cosine), k2 = k*k;
        return mix(f0,{1,1,1},k2*k2*k);
    }

    Vec3 direct(const Ray& ray, float nl) const {
#if ALPHA_PS1
        return mul(mul(base,ray.illumination),nl*(1-.5f*metallic));
#else
        const auto h = unit(add(view,ray.direction));
        const float nh = sat(dot(normal,h)), nv = sat(dot(normal,view));
        const auto f = fresnel(dot(view,h));
        const float a = roughness*roughness, a2 = a*a;
        const float d = nh*nh*(a2-1)+1;
        const float k = (roughness+1)*(roughness+1)*.125f;
        const float g = 4*(nl*(1-k)+k)*(nv*(1-k)+k);
        const auto specular = mul(f,a2/(d*d*g));
        const auto diffuse = mul(mul(base,sub({1,1,1},f)),1-metallic);
        return mul(mul(add(diffuse,specular),ray.illumination),nl);
#endif
    }
};

inline Vec3 bakedIrradiance(const Surface3D& surface, Vec3 n) {
    const auto x = rgb(n.x >= 0 ? surface.bakePX : surface.bakeNX);
    const auto y = rgb(n.y >= 0 ? surface.bakePY : surface.bakeNY);
    const auto z = rgb(n.z >= 0 ? surface.bakePZ : surface.bakeNZ);
    return add(add(mul(x,n.x*n.x),mul(y,n.y*n.y)),mul(z,n.z*n.z));
}
}

class Lighting3D {
    light3d::Storage<light3d::Source,4> lights_;
    light3d::Storage<light3d::Probe,2> probes_;
    light3d::Shadows shadows_;
    bool casting_{};

    void incident(unsigned id, Vec3 at, Vec3 normal, const Surface3D& surface, bool baking, auto visit) const {
        for (const auto& source : lights_) {
            if (baking ? !source.baked : surface.baked && source.baked) continue;
            light3d::Ray ray;
            if (!source.ray(at,ray)) continue;
            const float cosine = light3d::dot(normal,ray.direction);
            if (!(cosine > 0)) continue;
            if (source.shadows && surface.receiveShadows && shadows_.blocked(id,at,ray)) continue;
            visit(ray,cosine);
        }
    }

    unsigned illuminate(unsigned id, Vec3 at, Vec3 normal, Vec3 view, unsigned tint, const Surface3D& surface) const {
        using namespace light3d;
        const Brdf brdf(tint,normal,view,surface);
        auto color = mul(brdf.base,.08f + surface.emissive);
        if (surface.baked)
            color = light3d::add(color,mul(mul(brdf.base,bakedIrradiance(surface,normal)),1-brdf.metallic));
        incident(id,at,normal,surface,false,[&](const Ray& ray, float cosine) {
            color = light3d::add(color,brdf.direct(ray,cosine));
        });
        if (!probes_.empty() && surface.reflection > 0) {
            const float cosine = sat(dot(normal,view));
            const float y = 2*cosine*normal.y-view.y;
            Vec3 reflected{};
            for (const auto& probe : probes_)
                reflected = light3d::add(reflected,probe.sample(at,y,brdf.roughness));
            const auto f = mul(brdf.fresnel(cosine),surface.reflection*(1-.5f*brdf.roughness));
            color = light3d::add(color,mul(reflected,f));
        }
        return pack(color);
    }

public:
    void clear() { lights_.clear(); probes_.clear(); shadows_.clear(); casting_ = false; }
    bool active() const { return !lights_.empty() || !probes_.empty(); }
    bool castsShadows() const { return casting_; }

    bool add(const Transform& t, const Light3D& light) {
        using namespace light3d;
        if (!light.valid() || !finite(t.position) || !finite(t.rotation)) return false;
        const auto back = light.kind == Light3D::Point ? Vec3{} : axes(t.rotation).back;
        const bool spot = light.kind == Light3D::Spot;
        const float cutoff = spot ? std::cos(light.outerAngle*Basis::rad) : 0.f;
        const float width = spot ? std::cos(light.innerAngle*Basis::rad) - cutoff : 0.f;
        const float range = light.kind == Light3D::Directional ? 0.f : 1.f/(light.range*light.range);
        if (!append(lights_,Source{t.position,back,mul(rgb(light.color),light.intensity),range,cutoff,
                                   width > 0 ? 1.f/width : 0.f,spot,light.shadows,light.baked})) return false;
        casting_ |= light.shadows;
        return true;
    }
    bool add(const Transform& t, const ReflectionProbe3D& probe) {
        using namespace light3d;
        if (!probe.valid() || !finite(t.position)) return false;
        return append(probes_,Probe{t.position,mul(rgb(probe.sky),probe.intensity),
                                    mul(rgb(probe.ground),probe.intensity),1.f/(probe.range*probe.range)});
    }
    bool occluder(unsigned id, const Transform& transform, Vec3 half = {.5f,.5f,.5f}, Vec3 center = {}) {
        return shadows_.insert(id,transform,half,center);
    }
    void prepareShadows() { shadows_.prepare(); }

#if !ALPHA_PS1
    // Keep HDR values until the final quantization of a desktop lightmap.
    Vec3 staticIrradiance(unsigned id, Vec3 at, Vec3 normal) const {
        Vec3 sum{};
        incident(id,at,normal,{},true,[&](const light3d::Ray& ray,float cosine) {
            sum = light3d::add(sum,light3d::mul(ray.illumination,cosine));
        });
        return sum;
    }
    bool occluded(unsigned id, Vec3 at, Vec3 unitDirection, float distance) const {
        return shadows_.blocked(id,at,{unitDirection,distance,{}});
    }
#endif

    void bake(unsigned id, const Transform& transform, Surface3D& surface) const {
        auto sample = [&](Vec3 axis) {
            Vec3 sum{};
            incident(id,transform.position,axis,surface,true,[&](const light3d::Ray& ray,float cosine) {
                sum = light3d::add(sum,light3d::mul(ray.illumination,cosine));
            });
            return light3d::pack(sum);
        };
        surface.bakePX = sample({1,0,0});
        surface.bakeNX = sample({-1,0,0});
        surface.bakePY = sample({0,1,0});
        surface.bakeNY = sample({0,-1,0});
        surface.bakePZ = sample({0,0,1});
        surface.bakeNZ = sample({0,0,-1});
        surface.baked = true;
    }


    class Shade {
        const Lighting3D& scene_;
        unsigned id_;
        Transform transform_;
        light3d::Basis axes_;
        Vec3 eye_;
        Surface3D material_;
    public:
        Shade(const Lighting3D& scene, unsigned id, const Transform& transform, Vec3 eye, const Surface3D& material)
            : scene_(scene), id_(id), transform_(transform), axes_(light3d::axes(transform.rotation)),
              eye_(eye), material_(material) {}

        unsigned sample(Vec3 position, Vec3 normal, unsigned tint) const {
            using namespace light3d;
#if ALPHA_PS1
            if (scene_.probes_.empty() || material_.reflection == 0)
                return scene_.illuminate(id_,position,unit(normal),{},tint,material_);
#endif
            return scene_.illuminate(id_,position,unit(normal),unit(sub(eye_,position)),tint,material_);
        }
        unsigned tint(unsigned rgb) const {
            return sample(transform_.position,axes_.back,rgb);
        }
        // Local triangle centre and unnormalized cross product, precomputed
        // for shared primitive faces. Scale the normal by the cofactor matrix
        // to retain the winding of mirrors and avoid zero-scale division.
        unsigned face(Vec3 centre, Vec3 normal, unsigned tint) const {
            using namespace light3d;
            const auto s = transform_.scale;
            auto offset = mul(centre,s);
            auto n = mul(normal,Vec3{s.y*s.z, s.x*s.z, s.x*s.y});
            const auto r = transform_.rotation;
            if (r.x || r.y || r.z) {
                offset = axes_.world(offset);
                n = axes_.world(n);
            }
            return sample(light3d::add(transform_.position,offset),n,tint);
        }
        template<class Vertex>
        unsigned operator()(const Vertex& a, const Vertex& b, const Vertex& c, unsigned color) const {
            using namespace light3d;
            auto point = [](const Vertex& p) { return Vec3{p.x,p.y,p.z}; };
            const auto scale = transform_.scale;
            const auto centre = mul(light3d::add(light3d::add(point(a),point(b)),point(c)),1.f/3.f);
            const auto world = light3d::add(transform_.position,axes_.world(mul(centre,scale)));
            Vec3 n{};
            if constexpr (requires { a.nx; a.ny; a.nz; }) {
                const auto inverse = [](float f) { return std::abs(f) > 1e-8f ? 1.f/f : 0.f; };
                n = {(a.nx+b.nx+c.nx)*inverse(scale.x), (a.ny+b.ny+c.ny)*inverse(scale.y),
                     (a.nz+b.nz+c.nz)*inverse(scale.z)};
            }
            if (dot(n,n) < 1e-12f)
                n = cross(mul(sub(point(b),point(a)),scale),mul(sub(point(c),point(a)),scale));
            return sample(world,axes_.world(n),color);
        }
    };

    Shade shade(unsigned id, const Transform& transform, Vec3 eye, const Surface3D& material = {}) const {
        return Shade(*this,id,transform,eye,material);
    }
};
}
