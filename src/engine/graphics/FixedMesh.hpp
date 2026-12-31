#pragma once

#include <Alpha/Engine/detail/GameArenas.hpp>
#include <Alpha/Engine/Camera3D.hpp>
#include <Alpha/Engine/FixedScene.hpp>
#include <Alpha/Engine/Frame.hpp>
#include <Alpha/Engine/detail/GameBuffer.hpp>
#include <Alpha/Engine/detail/Primitive.hpp>
#include <Alpha/Renderer/detail/MeshBackend.hpp>
#if ALPHA_PS1
#include <Alpha/Engine/detail/FarProjection.hpp>
#include <Alpha/Engine/detail/BoxProjection.hpp>
#include <Alpha/Engine/FixedMath.hpp>
#endif
#include <type_traits>
#include <algorithm>
#include <cmath>
#include <new>

namespace Alpha::Engine {

// Optional draw() shade policy. The callback receives the original triangle
// index once if it emitted any fragments after clipping and winding tests.
template<class Sample>
struct MeshTriangleTints {
    Sample sample;
    unsigned first{};
    unsigned triangleTint(unsigned index) const { return sample(first + index); }
};

template<unsigned Vertices, unsigned Indices>
struct FixedMesh {
    static_assert(Vertices && Indices && Indices % 3 == 0);
    Vec3 vertices[Vertices]{};
    std::conditional_t<(Vertices <= 65536), std::uint16_t, unsigned> indices[Indices]{};
    unsigned tint{0xffffff};
    bool cullBack{};
};

namespace detail {
template<class Scene>
struct FixedCamera {
    Camera3D lens{};
    Transform view{.position = {0, 0, 5}, .rotation = {}};
#if ALPHA_PS1 && ALPHA_SCENE_VIEW_COMPONENTS
    unsigned mask = ~0u;

    bool visible(const auto& object) const {
        const RenderMask* layers = nullptr;
        if constexpr (Scene::template hasComponentType<RenderMask>)
            layers = object.template getComponent<RenderMask>();
        return mask & (layers ? layers->bits : 1u);
    }
#endif

    explicit FixedCamera(const Scene& scene, const RenderInterpolation* poses = nullptr) {
        if constexpr (Scene::template hasComponentType<Camera3D>) {
            unsigned selected = 0;
#if ALPHA_PS1 && ALPHA_SCENE_VIEW_COMPONENTS
            if constexpr (requires { scene.template has<Camera3D>(); })
                if (!scene.template has<Camera3D>()) return;
            bool fallback = false;
#endif
            scene.eachObject([&](const auto& object) {
                if (!object.active()) return;
                const auto* camera = object.template getComponent<Camera3D>();
                if (!camera) return;
                const auto* transform = object.template getComponent<Transform>();
                if (!transform) return;
#if ALPHA_PS1 && ALPHA_SCENE_VIEW_COMPONENTS
                const CameraView* settings = nullptr;
                if constexpr (Scene::template hasComponentType<CameraView>)
                    settings = object.template getComponent<CameraView>();
                const bool secondary = settings && settings->channel;
                if (selected && secondary != fallback) {
                    if (secondary) return;
                    selected = 0;
                }
#endif
                if (selected && (camera->priority < lens.priority ||
                                 (camera->priority == lens.priority && object.id() >= selected))) return;
                lens = *camera;
                view = displayPose(poses, object, *transform);
                selected = object.id();
#if ALPHA_PS1 && ALPHA_SCENE_VIEW_COMPONENTS
                fallback = secondary;
                mask = settings ? settings->mask : ~0u;
#endif
            });
        }
    }
};

#if ALPHA_PS1
template<unsigned Capacity>
class MeshFaces {
    using Faces = MeshTriangle[Capacity];
    static_assert(std::is_trivially_copyable_v<MeshTriangle> && std::is_aggregate_v<MeshTriangle>);
    alignas(Faces) unsigned char bytes_[sizeof(Faces)];
public:
    bool ensure(unsigned count) const noexcept { return count <= Capacity; }
    MeshTriangle* data() noexcept { return *std::launder(reinterpret_cast<Faces*>(bytes_)); }
    MeshTriangle& operator[](unsigned index) noexcept { return data()[index]; }
};
#else
template<unsigned Capacity>
using MeshFaces = GameBuffer<MeshTriangle, Capacity>;
#endif

template<class T, bool Deferred>
class MeshStorage {
    T storage_{};
public:
    bool prepare() const noexcept { return true; }
    T* operator->() noexcept { return &storage_; }
};

template<class T>
class MeshStorage<T, true> {
    T* storage_{};
public:
    MeshStorage() = default;
    MeshStorage(const MeshStorage&) = delete;
    MeshStorage& operator=(const MeshStorage&) = delete;
    ~MeshStorage() { reset(); }
    void reset() noexcept {
        if (!storage_) return;
        storage_->~T();
        detail::frameArena().release(storage_);
        storage_ = nullptr;
    }
    bool prepare() noexcept {
        if (storage_) return true;
        auto* memory = detail::frameArena().allocate(sizeof(T));
        if (!memory) return false;
        storage_ = ::new (memory) T;
        return true;
    }
    T* operator->() noexcept { return storage_; }
};
}

template<unsigned MaxVertices, unsigned MaxTriangles, bool Deferred = false>
class FixedMeshRenderer {
    static_assert(bool(MaxVertices) == bool(MaxTriangles));
    using Point = DrawCommand::Point;
    using Axes = detail::MeshAxes;
    using UV = detail::MeshUV;
    using Backend = detail::MeshBackend<MaxVertices, MaxTriangles>;
    struct Corner { Vec3 point; UV uv; };
    DrawSurface surface_{};
    Sprite uv_{};
    bool mapped() const {
#if !ALPHA_PS1
        if (surface_.material) return true;
#endif
        return uv_.w != 0;
    }
    unsigned tint_ = 0xffffff;

    struct Workspace {
        Backend backend;
        detail::GameBuffer<unsigned char, MaxVertices> outside;
        detail::MeshFaces<MaxTriangles> faces;
#if ALPHA_SOFTWARE_PREVIEW_LIGHT && !ALPHA_PS1
        detail::GameBuffer<Point, 0> projected;
#endif
    };
    detail::MeshStorage<Workspace, Deferred> workspace_;
    unsigned accelerated_{};
    unsigned count_{};
    Vec3 eye_;
    Axes view_;
#if ALPHA_PS1
    bool straight_{}, boxViewport_{};
#endif
    float halfW_{}, halfH_{}, focal_{}, near_{}, far_{};

    static bool valid(Vec3 v, float limit = 1e30f) { return Backend::valid(v, limit); }

    static Axes rotation(Vec3 v, [[maybe_unused]] bool quantizeYaw = false) {
        if (!v.x && !v.y && !v.z) return {{1,0,0}, {0,1,0}, {0,0,1}};
#if ALPHA_PS1
        // Cameras and narrow fields of view need sub-step yaw precision.
        if (quantizeYaw && !v.x && !v.z) {
            const auto phase = FixedMath::phaseFromDegrees(v.y);
            const float s = FixedMath::toFloat<12>(FixedMath::sin12(phase));
            const float c = FixedMath::toFloat<12>(FixedMath::cos12(phase));
            return {{c,0,-s}, {0,1,0}, {s,0,c}};
        }
#endif
        const float sx = detail::fixedSine(v.x), sy = detail::fixedSine(v.y), sz = detail::fixedSine(v.z);
        const float cx = detail::fixedSine(90 + v.x), cy = detail::fixedSine(90 + v.y), cz = detail::fixedSine(90 + v.z);
        return {{cz*cy, sz*cy, -sy},
                {cz*sy*sx - sz*cx, sz*sy*sx + cz*cx, cy*sx},
                {cz*sy*cx + sz*sx, sz*sy*cx - cz*sx, cy*cx}};
    }

    static float dot(Vec3 a, Vec3 b) { return a.x*b.x + a.y*b.y + a.z*b.z; }

    Vec3 camera(Vec3 v) const {
#if ALPHA_PS1
        if (straight_) return {v.x * focal_, -v.y * focal_, -v.z};
#endif
        return {dot(v, view_.x) * focal_, -dot(v, view_.y) * focal_, -dot(v, view_.z)};
    }

    float distance(Vec3 v, unsigned plane) const {
        switch (plane) {
            case 0: return v.z - near_;
            case 1: return far_ - v.z;
            case 2: return halfW_ * v.z + v.x;
            case 3: return halfW_ * v.z - v.x;
            case 4: return halfH_ * v.z + v.y;
            default: return halfH_ * v.z - v.y;
        }
    }

    Point project(Vec3 v) const {
        auto coordinate = [](float x, float half) {
            return short(x <= -half ? 0 : x >= half ? half * 2 : half + x + .5f);
        };
        return {coordinate(v.x / v.z, halfW_), coordinate(v.y / v.z, halfH_)};
    }

    bool appendFace(unsigned& count, Point p, Point q, Point r, float depth, unsigned color,
                    DrawCommand::TriangleUV mapping) {
        if (count == ~0u || !workspace_->faces.ensure(count + 1)) return false;
        workspace_->faces[count++] = {{{p, q, r, r}, color, uv_.u, uv_.v, uv_.w, uv_.h, surface_, mapping}, depth};
        return true;
    }

    bool emit(unsigned& count, Point p, Point q, Point r, float depth, unsigned tint, bool cull,
              UV a, UV b, UV c) {
        const int area = (q.x - p.x) * (r.y - p.y) - (q.y - p.y) * (r.x - p.x);
        if (area && (!cull || area < 0)) {
            DrawCommand::TriangleUV mapping;
            if (mapped()) {
                const auto range = uv_.w ? uv_ : Sprite{0, 0, 255, 255};
                mapping = {{detail::meshTexel(range, a), detail::meshTexel(range, b), detail::meshTexel(range, c)}, true};
            }
            return appendFace(count, p, q, r, depth, detail::modulate(tint, tint_), mapping);
        }
        return true;
    }

    bool triangle(unsigned& count, Corner a, Corner b, Corner c, unsigned planes, unsigned tint, bool cull) {
        if (!planes)
            return emit(count, project(a.point), project(b.point), project(c.point), a.point.z + b.point.z + c.point.z,
                        tint, cull, a.uv, b.uv, c.uv);
        Corner input[9]{a,b,c}, output[9];
        auto* src = input;
        auto* dst = output;
        unsigned size = 3;
        for (unsigned plane = 0; plane < 6; ++plane) {
            if (!(planes & (1u << plane))) continue;
            unsigned written = 0;
            auto previous = src[size - 1];
            float d = distance(previous.point, plane);
            for (unsigned i = 0; i < size; ++i) {
                const auto next = src[i];
                const float e = distance(next.point, plane);
                if ((d < 0 && e > 0) || (d > 0 && e < 0)) {
                    if (written == 9) return false;
                    const float t = d / (d - e);
                    Vec3 edge{previous.point.x * (1 - t) + next.point.x * t,
                              previous.point.y * (1 - t) + next.point.y * t,
                              previous.point.z * (1 - t) + next.point.z * t};
                    if (plane == 0 || edge.z < near_) edge.z = near_;
                    if (plane == 1) edge.z = far_;
                    UV uv{};
                    if (mapped()) {
                        uv.u = previous.uv.u * (1 - t) + next.uv.u * t;
                        uv.v = previous.uv.v * (1 - t) + next.uv.v * t;
                    }
                    dst[written++] = {edge, uv};
                }
                if (e >= 0) {
                    if (written == 9) return false;
                    dst[written++] = next;
                }
                previous = next;
                d = e;
            }
            if (written < 3) return true;
            size = written;
            auto* swap = src;
            src = dst;
            dst = swap;
        }
        const auto p = project(src[0].point);
        auto q = project(src[1].point);
        for (unsigned i = 2; i < size; ++i) {
            const auto r = project(src[i].point);
            const auto depth = src[0].point.z + src[i - 1].point.z + src[i].point.z;
            if (!emit(count, p, q, r, depth, tint, cull, src[0].uv, src[i-1].uv, src[i].uv)) return false;
            q = r;
        }
        return true;
    }

public:
    void setSurface(DrawSurface surface, Sprite uv, unsigned tint) noexcept {
        surface_ = surface;
        uv_ = uv;
        tint_ = tint;
    }

    unsigned acceleratedVertices() const noexcept { return accelerated_; }

    void endFrame() noexcept {
        count_ = 0;
        focal_ = 0;
        if constexpr (Deferred) workspace_.reset();
    }

    Vec3 eye() const noexcept { return eye_; }

#if ALPHA_PS1
    // The caller supplies the unit cube's face order and shading. A declined
    // projection leaves the draw list unchanged for the normal mesh path.
    bool tryBox(const Transform& t, const unsigned (&cube)[6][6], auto&& shade, Status& result) {
        if (!boxViewport_ || mapped() || MaxVertices < 8) return false;
        detail::BoxProjection box;
        using Result = detail::BoxProjection::Result;
        switch (box.project(t, eye_, focal_, near_, far_)) {
            case Result::Clip: return false;
            case Result::Outside: return true;
            case Result::Ready: break;
        }
        unsigned count = count_;
        for (unsigned face=0; face<6; ++face) {
            const auto& list = cube[face];
            // Both vertical edges of a side project to constant X. Their
            // heights have the same sign (or round to zero), so one X
            // comparison rejects a whole back face, even for mirrored Y.
            if (face < 4) {
                const int dx = box.corner(list[1]).x - box.corner(list[0]).x;
                if ((std::bit_cast<unsigned>(t.scale.y) >> 31) ? dx >= 0 : dx <= 0) continue;
            }
            unsigned color{};
            bool visible{};
            for (unsigned k : {0u,3u}) {
                const auto a=list[k], b=list[k+1], c=list[k+2];
                const auto p=box.corner(a), q=box.corner(b), r=box.corner(c);
                if ((q.x-p.x)*(r.y-p.y) >= (q.y-p.y)*(r.x-p.x) || box.outside(p,q,r)) continue;
                if (!visible) color = detail::modulate(shade(list, face), tint_);
                visible = true;
                const float depth = FixedMath::toFloat<12>(box.depth(a)+box.depth(b)+box.depth(c));
                if (!appendFace(count, p, q, r, depth, color, {})) {
                    result = fail("Mesh triangle capacity exceeded");
                    return true;
                }
            }
        }
        count_=count;
        return true;
    }

    // Conservative sphere for unit primitives, including non-uniform scales.
    bool outsideUnitBox(const Transform& t) const noexcept {
        if (!focal_ || !valid(t.position) || !valid(t.scale) || !valid(t.rotation,1e7f)) return false;
        const auto centre = camera({t.position.x-eye_.x,t.position.y-eye_.y,t.position.z-eye_.z});
        const float radius = std::max({std::abs(t.scale.x),std::abs(t.scale.y),std::abs(t.scale.z)});
        return centre.z + radius < near_ || centre.z - radius > far_ ||
            std::abs(centre.x) > halfW_ * (centre.z + radius) + radius * focal_ ||
            std::abs(centre.y) > halfH_ * (centre.z + radius) + radius * focal_;
    }
#endif

    // Resolve before loading a model. Bounded meshes outside the camera need
    // neither a resource lease nor vertex transformation or clipping.
    template<class ModelRef>
    const ModelRef* lodModel(const auto& lod, const ModelRef& base, const Transform& t) const noexcept {
        if (!lod.radius) return &lod.select(base,t.position,eye_);
        const auto p=camera({t.position.x-eye_.x,t.position.y-eye_.y,t.position.z-eye_.z});
        if (!lod.visible(t,p,focal_,halfW_,halfH_,near_,far_)) return nullptr;
        return &lod.select(base,t,eye_,focal_,halfH_);
    }

    [[nodiscard]] Status begin(unsigned width, unsigned height, Transform view = {.position={0,0,5}, .rotation={}},
                               Camera3D lens = {}, float nearPlane = .1f, float farPlane = 4096) {
        count_ = 0;
        accelerated_ = 0;
        focal_ = 0;
        if (!width || width > 16383 || !height || height > 16383 ||
            !valid(view.position) || !valid(view.rotation, 1e7f) ||
            !(lens.verticalFov > 0 && lens.verticalFov < 180 &&
              nearPlane > 0 && farPlane > nearPlane && farPlane <= 1e30f))
            return fail("Invalid mesh camera");
        const float half = lens.verticalFov * .5f;
        const float s = detail::fixedSine(half);
        if (!(s > 0)) return fail("Invalid field of view");
        const float focal = (height * .5f) * detail::fixedSine(90 - half) / s;
        if (!(focal > 0 && focal <= 1e30f)) return fail("Invalid focal length");
        if (!workspace_.prepare()) return fail("Mesh workspace allocation failed");
        if constexpr (requires { workspace_->backend.begin(); }) workspace_->backend.begin();
        eye_ = view.position;
#if ALPHA_PS1
        straight_ = !view.rotation.x && !view.rotation.y && !view.rotation.z;
        boxViewport_ = straight_ && width == 320 && height == 240;
#endif
        view_ = rotation(view.rotation);
        halfW_ = width * .5f;
        halfH_ = height * .5f;
        focal_ = focal;
        near_ = nearPlane;
        far_ = farPlane;
        return {};
    }

    template<class Vertex, class Index, class Shade = std::nullptr_t>
    [[nodiscard]] Status draw(const Transform& t, const Vertex* vertices, unsigned vertexCount,
                              const Index* indices, unsigned indexCount, unsigned tint = 0xffffff,
                              bool cullBack = false, bool screen = false, const Shade& shade = nullptr) {
        static_assert(std::is_unsigned_v<Index> && sizeof(Index) <= sizeof(unsigned));
        constexpr bool deferredTint = requires { shade.triangleTint(0u); };
        if (!focal_ || !vertices || !indices || !vertexCount ||
            !indexCount || indexCount % 3 || !valid(t.rotation, 1e7f) || !valid(t.position) || !valid(t.scale))
            return fail("Invalid mesh or transform");
        auto validFace = [&](unsigned i) {
            const auto a = indices[i], b = indices[i + 1], c = indices[i + 2];
            return a < vertexCount && b < vertexCount && c < vertexCount && a != b && b != c && c != a;
        };
        if constexpr (MaxVertices) {
            if (vertexCount > MaxVertices) {
                if constexpr (MaxVertices >= 3 && std::is_same_v<Vertex, ModelVertex>) {
                    constexpr unsigned batch = MaxVertices < 24 ? MaxVertices / 3 * 3 : 24;
                    ModelVertex corners[batch];
                    Index local[batch];
                    for (unsigned i = 0; i < batch; ++i) local[i] = static_cast<Index>(i);
                    const auto before = count_, fast = accelerated_;
                    for (unsigned start = 0; start < indexCount;) {
                        const unsigned n = indexCount - start < batch ? indexCount - start : batch;
                        for (unsigned i = 0; i < n; i += 3) {
                            if (!validFace(start + i)) {
                                count_ = before;
                                accelerated_ = fast;
                                return fail("Invalid mesh index");
                            }
                            for (unsigned j = 0; j < 3; ++j) corners[i + j] = vertices[indices[start + i + j]];
                        }
                        auto submit = [&](const auto& policy) {
                            return draw(t, corners, n, local, n, tint, cullBack, screen, policy);
                        };
                        auto batchStatus = [&]() {
                            if constexpr (deferredTint) {
                                auto next = shade;
                                next.first += start / 3;
                                return submit(next);
                            } else return submit(shade);
                        }();
                        if (!batchStatus) {
                            count_ = before;
                            accelerated_ = fast;
                            return batchStatus;
                        }
                        start += n;
                    }
                    return {};
                }
                return fail("Mesh vertex capacity exceeded");
            }
        }
        Axes basis;
        Vec3 p;
        auto transform = [&] {
            const auto axes = rotation(t.rotation, focal_ < 512);
            basis = screen ? axes : Axes{camera(axes.x), camera(axes.y), camera(axes.z)};
            p = screen ? Vec3{t.position.x - halfW_, t.position.y - halfH_, near_} :
                camera({t.position.x - eye_.x, t.position.y - eye_.y, t.position.z - eye_.z});
        };
        if constexpr (requires { workspace_->backend.transform(t, screen, basis, p, transform); })
            workspace_->backend.transform(t, screen, basis, p, transform);
        else transform();

        const auto& [x, y, z] = basis;
        unsigned count = count_;
        auto applyTint = [&](unsigned before, unsigned i) {
            if constexpr (deferredTint) {
                if (before == count) return;
                auto color = detail::modulate(shade.triangleTint(i / 3), tint_);
                if constexpr (requires { shade.display(color); }) color = shade.display(color);
                while (before < count) workspace_->faces[before++].command.color = color;
            }
        };
        if constexpr ((std::is_same_v<Shade, std::nullptr_t> || deferredTint) && requires { workspace_->backend.project({}, vertices, vertexCount); }) {
#if ALPHA_PS1 && !ALPHA_FIXED_SOFTWARE
            detail::MeshProjection lens{x, y, z, p, t.scale, unsigned(halfW_ * 2), unsigned(halfH_ * 2), near_, far_};
            const detail::FarProjection range(p.z);
            range.apply(lens);
            if (!screen && workspace_->backend.project(lens, vertices, vertexCount)) {
#else
            if (!screen && workspace_->backend.project({x, y, z, p, t.scale, unsigned(halfW_ * 2), unsigned(halfH_ * 2),
                                             near_, far_}, vertices, vertexCount)) {
#endif
                const unsigned batch = deferredTint ? 3u : indexCount;
                for (unsigned i = 0; i < indexCount; i += batch) {
                    const auto before = count;
                    auto status = workspace_->backend.emit(vertices, vertexCount, indices + i, batch, uv_, surface_,
                                                detail::modulate(tint, tint_), cullBack, workspace_->faces.data(), count);
                    if (!status) return status;
                    applyTint(before, i);
                }
#if ALPHA_PS1 && !ALPHA_FIXED_SOFTWARE
                if (range.exponent) {
                    for (unsigned i=count_; i<count; ++i) {
                        auto& depth = workspace_->faces[i].depth;
                        depth = range.restore(depth);
                    }
                }
#endif
                count_ = count;
                accelerated_ += vertexCount;
                return {};
            }
        }
#if !ALPHA_PS1
        // Small indexed primitives share most corners. Keep projected
        // pixels on the stack only for vertices inside all six planes.
        Point localPixels[16];
        auto* pixels = localPixels;
        bool cachePixels = vertexCount <= std::size(localPixels) && vertexCount < indexCount;
#if ALPHA_SOFTWARE_PREVIEW_LIGHT
        // A dense indexed model shares vertices across many faces. Project
        // each visible point once and retain the storage between frames.
        if constexpr (deferredTint && !MaxVertices) {
            if (!cachePixels && vertexCount <= indexCount / 2 && workspace_->projected.ensure(vertexCount)) {
                pixels = workspace_->projected.data();
                cachePixels = true;
            }
        }
#endif
#endif
        auto* v = workspace_->backend.positions(vertexCount);
        if (!v || !workspace_->outside.ensure(vertexCount)) return fail("Mesh vertex allocation failed");
        for (unsigned i = 0; i < vertexCount; ++i) {
            const auto& source = vertices[i];
            const float a = source.x * t.scale.x, b = source.y * t.scale.y, c = source.z * t.scale.z;
            auto& vertex = v[i];
            vertex = {p.x + a*x.x + b*y.x + c*z.x,
                      p.y + a*x.y + b*y.y + c*z.y,
                      p.z + a*x.z + b*y.z + c*z.z};
            if (screen) vertex = {vertex.x * near_, vertex.y * near_, near_};
            if (!valid(vertex)) return fail("Invalid mesh vertex");
#if ALPHA_PS1
            unsigned mask = 0;
            for (unsigned plane = 0; plane < 6; ++plane)
                if (distance(vertex, plane) < 0) mask |= 1u << plane;
#else
            const auto outside = [&](unsigned plane) { return unsigned(distance(vertex, plane) < 0) << plane; };
            const unsigned mask = outside(0) | outside(1) | outside(2) | outside(3) | outside(4) | outside(5);
            if (cachePixels && !mask) pixels[i] = project(vertex);
#endif
            workspace_->outside[i] = static_cast<unsigned char>(mask);
        }
        for (unsigned i = 0; i < indexCount; i += 3) {
            const auto a = indices[i], b = indices[i + 1], c = indices[i + 2];
            if (!validFace(i)) return fail("Invalid mesh index");
            UV ta{0,0}, tb{1,0}, tc{1,1};
            if constexpr (requires { vertices[a].u; vertices[a].v; }) {
                if (mapped()) {
                    auto sample = [&](unsigned i) { return UV{float(vertices[i].u), float(vertices[i].v)}; };
                    ta = sample(a); tb = sample(b); tc = sample(c);
                    if (!valid({ta.u, tb.u, tc.u}) || !valid({ta.v, tb.v, tc.v})) return fail("Invalid mesh UV");
                }
            }
            if (workspace_->outside[a] & workspace_->outside[b] & workspace_->outside[c]) continue;
            const auto planes = workspace_->outside[a] | workspace_->outside[b] | workspace_->outside[c];
            unsigned color = tint;
            if constexpr (!deferredTint && !std::is_same_v<Shade, std::nullptr_t>)
                color = shade(vertices[a], vertices[b], vertices[c], tint);
            const auto before = count;
            const bool emitted =
#if !ALPHA_PS1
                cachePixels && !planes
                ? emit(count, pixels[a], pixels[b], pixels[c], v[a].z + v[b].z + v[c].z, color, cullBack, ta, tb, tc)
                :
#endif
                triangle(count, {v[a], ta}, {v[b], tb}, {v[c], tc}, planes, color, cullBack);
            if (!emitted) return fail("Mesh clipping or triangle capacity exceeded");
            applyTint(before, i);
        }
        count_ = count;
        return {};
    }

    template<class Vertex, unsigned N, class Index, unsigned M>
    [[nodiscard]] Status draw(const Transform& t, const Vertex (&vertices)[N], const Index (&indices)[M],
                              unsigned tint = 0xffffff, bool cullBack = false) {
        return draw(t, vertices, N, indices, M, tint, cullBack);
    }

    template<unsigned N, unsigned M>
    [[nodiscard]] Status draw(const Transform& t, const FixedMesh<N, M>& mesh) {
        return draw(t, mesh.vertices, mesh.indices, mesh.tint, mesh.cullBack);
    }

    unsigned size() const { return count_; }

    template<class Scene, class Encoder, class Paint = std::nullptr_t>
    [[nodiscard]] Status process(const Scene& scene, Encoder& encoder,
                                 unsigned width, unsigned height, float nearPlane = .1f, float farPlane = 4096,
                                 Paint paint = nullptr) {
        return processView(scene, encoder, width, height, nearPlane, farPlane, paint,
                           detail::FixedCamera{scene, detail::frameInterpolation(encoder)});
    }

    template<class Scene, class Encoder, class Paint>
    [[nodiscard]] Status processView(const Scene& scene, Encoder& encoder, unsigned width, unsigned height,
                                     float nearPlane, float farPlane, Paint&& paint, const detail::FixedCamera<Scene>& camera) {
        auto status = begin(width, height, camera.view, camera.lens, nearPlane, farPlane);
        if (!status) return status;
        if constexpr (requires { scene.drawMeshes(*this, paint); }) {
#if ALPHA_PS1 && ALPHA_SCENE_VIEW_COMPONENTS
            auto filtered = [&](const auto& object, auto&& draw) -> Status
                requires (requires { paint(object, draw); } || requires { draw(); }) {
                if (!camera.visible(object)) return {};
                if constexpr (std::is_same_v<std::remove_cvref_t<Paint>, std::nullptr_t>) return draw();
                else return paint(object, draw);
            };
            status = scene.drawMeshes(*this, filtered);
#else
            status = scene.drawMeshes(*this, paint);
#endif
        } else scene.eachObject([&](const auto& object) {
            if (!status || !object.active()) return;
#if ALPHA_PS1 && ALPHA_SCENE_VIEW_COMPONENTS
            if (!camera.visible(object)) return;
#endif
            const auto* t = object.template getComponent<Transform>();
            if (!t) return;
            t = &detail::displayPose(detail::frameInterpolation(encoder), object, *t);
            scene.eachType([&]<class T>() {
                if constexpr (requires(const T& mesh) { draw(*t, mesh); }) {
                    if (status)
                        if (auto* mesh = object.template getComponent<T>()) status = draw(*t, *mesh);
                }
            });
        });
        if (!status) { count_ = 0; return status; }
        return submit(encoder);
    }

    template<class Encoder>
    [[nodiscard]] Status submit(Encoder& encoder) {
        if (!count_) return {};
        const auto* order = workspace_->backend.depthOrder(workspace_->faces.data(), count_);
        if (!order) return fail("Mesh order allocation failed");
        auto status = encoder.batch([&]() -> Status {
            for (unsigned i = 0; i < count_; ++i) {
                if (!encoder.submit(workspace_->faces[order[i]].command))
                    return fail("Full render queue");
            }
            return {};
        });
        if (status) count_ = 0;
        return status;
    }
};

}
