#pragma once

#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Engine/SourceIndex.hpp>
#include <Alpha/Engine/GameMesh.hpp>
#include <Alpha/Engine/Primitive3D.hpp>
#include <Alpha/Contracts/Rectangle.hpp>
#include <array>
#if ALPHA_EDITOR
#include <atomic>
#include <bit>
#include <new>
#endif
#include "Components.hpp"
#include "Hierarchy.hpp"
#if ALPHA_EDITOR || ALPHA_SCENE_SPRITES
#include "SpriteClip.hpp"
#endif

namespace Alpha::Engine::Levels {

enum class Role { Rectangle, Camera, Cube, Pyramid, Model, Empty2D, Empty3D };

constexpr bool canvasSpace(Role role) {
#if ALPHA_PS1 && ALPHA_SCENE_ALL_RENDERED
    return role == Role::Rectangle;
#else
    return role == Role::Rectangle || role == Role::Empty2D;
#endif
}
constexpr bool meshShape(Role role) { return role == Role::Cube || role == Role::Pyramid || role == Role::Model; }

constexpr Role Primitive3D::role() const {
    return shape == Shape::Pyramid ? Role::Pyramid : Role::Cube;
}

struct PrimitiveSpec {
    Role shape{Role::Empty3D};
    Vec3 size{100, 100, 100};
    unsigned color{0xffffff};
    const char* material{};
    constexpr explicit operator bool() const { return shape == Role::Cube || shape == Role::Pyramid; }
};

struct Placement {
    const char* name;
    Role role;
    float x, y;
    Rectangle rectangle;
    float z{}, depth{100};
    Vec3 rotation{};
    Vec3 scale{1, 1, 1};
    int parent{-1};
    const char* material{};
    const Component* components{};
    unsigned componentCount{};
    const char* model{};
#if ALPHA_EDITOR || ALPHA_SCENE_SPRITES
    const SpriteClip* clip{};
#endif
#if !ALPHA_PS1 || ALPHA_SCENE_MULTI_RENDERER
    PrimitiveSpec secondary{};
    Vec3 relativeSize() const {
        return {secondary.size.x / rectangle.width, secondary.size.y / rectangle.height, secondary.size.z / depth};
    }
    Transform primitiveTransform() const {
        auto t = transform();
        t.scale = {secondary.size.x * .01f * scale.x, secondary.size.y * .01f * scale.y,
                   secondary.size.z * .01f * scale.z};
        return t;
    }
#endif
    unsigned rgb() const {
        return unsigned(rectangle.r) << 16 | unsigned(rectangle.g) << 8 | rectangle.b;
    }
    Primitive3D primitive() const {
        using Shape = Primitive3D::Shape;
        return {role == Role::Pyramid ? Shape::Pyramid : Shape::Cube, rgb()};
    }

    Transform transform() const {
        if (canvasSpace(role))
            return {.position = {x, y, 0}, .rotation = {0,0,rotation.z}};
        Transform result{.position = {x * .01f, y * .01f, z * .01f}, .rotation = rotation};
        if (role != Role::Camera)
            result.scale = {rectangle.width * .01f * scale.x, rectangle.height * .01f * scale.y,
                            depth * .01f * scale.z};
        return result;
    }
};

#if !ALPHA_PS1 || ALPHA_SCENE_MULTI_RENDERER
constexpr Placement withPrimitive(Placement placement, PrimitiveSpec primitive) {
    placement.secondary = primitive;
    return placement;
}
#endif

#if ALPHA_EDITOR
// All views of a staged level borrow one cache, just as they borrow the ID
// array. Packed games use the resolver emitted at compile time instead.
struct SourceIndex {
    SourceIndex() = default;
    SourceIndex(const SourceIndex&) = delete;
    SourceIndex& operator=(const SourceIndex&) = delete;
    ~SourceIndex() { delete[] slots_.load(std::memory_order_relaxed); }

    static constexpr unsigned capacity(unsigned count) {
        return count < 16 || count > (1u << 30) ? 0 : std::bit_ceil(count + count / 2);
    }
    static constexpr unsigned bucket(unsigned id, unsigned mask) {
        const auto mixed = (id ^ (id >> 16)) * 0x9e3779b9u;
        return (mixed ^ (mixed >> 16)) & mask;
    }
    // Slot zero denotes an empty bucket.
    static constexpr void build(const unsigned* ids, unsigned count, unsigned* slots) {
        const auto size = capacity(count);
        if (!size) return;
        const auto mask = size - 1;
        for (unsigned i = 0; i < count; ++i) {
            auto at = bucket(ids[i], mask);
            while (slots[at]) at = (at + 1) & mask;
            slots[at] = i + 1;
        }
    }
    template<std::size_t N> static consteval auto packed(const unsigned (&ids)[N]) {
        std::array<unsigned, capacity(N)> slots{};
        build(ids, N, slots.data());
        return slots;
    }

    static constexpr unsigned find(const unsigned* ids, unsigned count, const unsigned* slots, unsigned id) {
        const auto mask = capacity(count) - 1;
        auto at = bucket(id, mask);
        while (const auto slot = slots[at]) {
            if (ids[slot - 1] == id) return slot - 1;
            at = (at + 1) & mask;
        }
        return count;
    }
    bool ready() const { return slots_.load(std::memory_order_acquire) != nullptr; }
    const unsigned* get(const unsigned* ids, unsigned count) const {
        if (auto* table = slots_.load(std::memory_order_acquire)) return table;
        return initialize(ids, count);
    }

private:
    mutable std::atomic<unsigned*> slots_{};
    mutable std::atomic_flag attempted_{};

    // A concurrent first reader can scan the immutable IDs while another
    // builds the table. A failed allocation falls back for the entire session.
    const unsigned* initialize(const unsigned* ids, unsigned count) const {
        if (attempted_.test(std::memory_order_relaxed) || attempted_.test_and_set(std::memory_order_relaxed))
            return nullptr;
        const unsigned size = capacity(count);
        if (!size) return nullptr;
        auto* slots = new (std::nothrow) unsigned[size]{};
        if (!slots) return nullptr;
        build(ids, count, slots);
        slots_.store(slots, std::memory_order_release);
        return slots;
    }
};
#endif

struct Level {
    const char* name;
    const Placement* objects;
    unsigned count;
    int camera{-1};
    int canvasWidth{320}, canvasHeight{240};
#if !ALPHA_PS1 || ALPHA_SCENE_WORLD || ALPHA_SCENE_ADVANCED_PHYSICS || ALPHA_SCENE_CAMERA_RIG || ALPHA_SCENE_OBJECT_REFS
    const unsigned* sourceIds{};
#if ALPHA_EDITOR
    using Index = SourceIndex;
    const Index* sourceIndex{};
    std::size_t sourceIndexBytes() const {
        return sourceIndex && sourceIndex->ready() ? Index::capacity(count) * sizeof(unsigned) : 0;
    }
    bool prepareSourceIndex() const {
        return sourceIndex && sourceIds && sourceIndex->get(sourceIds, count);
    }
#else
    SourceResolver sourceIndex{};
#endif
    constexpr unsigned sourceSlot(unsigned id) const {
        if (!id || !sourceIds) return count;
#if ALPHA_EDITOR
        if (sourceIndex)
            if (const auto* slots = sourceIndex->get(sourceIds, count))
                return Index::find(sourceIds, count, slots, id);
#else
        if (sourceIndex) return sourceIndex(id);
#endif
        for (unsigned i = 0; i < count; ++i)
            if (sourceIds[i] == id) return i;
        return count;
    }
#endif
};

struct CameraSelection {
    int index{-1}, priority{};
    void consider(unsigned candidate, int value) {
        if (index >= 0 && value <= priority) return;
        index = int(candidate);
        priority = value;
    }
};

struct View {
    int x{}, y{};
    unsigned width{320}, height{240};

    float fit(unsigned canvasWidth, unsigned canvasHeight) {
        const float sx = float(width) / canvasWidth, sy = float(height) / canvasHeight;
        const float scale = sx < sy ? sx : sy;
        const unsigned w = sx <= sy ? width : unsigned(canvasWidth * scale);
        const unsigned h = sy <= sx ? height : unsigned(canvasHeight * scale);
        x += int((width - w) / 2);
        y += int((height - h) / 2);
        width = w ? w : 1;
        height = h ? h : 1;
        return scale;
    }
};

struct Target {
    GameFrame& frame;
    View view;
    Status batch(auto&& emit) { return frame.batch(emit); }
    bool submit(DrawCommand command) {
        for (auto& p : command.points) {
            p.x += view.x;
            p.y += view.y;
        }
        return frame.submit(command);
    }
};

#if !ALPHA_PS1
// Emit one strip at a time. UVs stay continuous and the temporary storage is independent of face area.
inline Status litFace(GameMeshRenderer& meshes, const Transform& pose, const Vec3& origin,
                      const Vec3& right, const Vec3& top, unsigned color, const Lighting3D::Shade& shade) {
    constexpr unsigned limit = 16;
    struct Corner { float x, y, z, u, v; };
    Corner corners[(limit+1)*2];
    unsigned order[limit*6];
    const auto u = light3d::sub(right,origin);
    const auto v = light3d::sub(top,origin);
    auto divisions = [&](Vec3 axis) {
        const auto size = light3d::mul(axis, pose.scale);
        const float length = std::max({std::abs(size.x), std::abs(size.y), std::abs(size.z)});
        return length >= limit*.5f ? limit : length > .5f ? unsigned(2*length+.5f) : 1u;
    };
    const auto columns = divisions(u), rows = divisions(v);
    for (unsigned i=0; i<columns; ++i) {
        unsigned j = i*6, a = i*2;
        order[j] = a; order[j+1] = a+2; order[j+2] = a+3;
        order[j+3] = a; order[j+4] = a+3; order[j+5] = a+1;
    }
    auto point = [&](float x, float y) {
        const auto p = light3d::add(origin,light3d::add(light3d::mul(u,x), light3d::mul(v,y)));
        return Corner{p.x,p.y,p.z,x,1.f-y};
    };
    for (unsigned y=0; y<rows; ++y) {
        for (unsigned x=0; x<=columns; ++x) {
            corners[2*x] = point(float(x)/columns, float(y)/rows);
            corners[2*x+1] = point(float(x)/columns, float(y+1)/rows);
        }
        if (auto status = meshes.draw(pose, corners, 2*(columns+1), order, 6*columns, color,
                                      true, false, shade); !status) return status;
    }
    return {};
}
#endif

inline Status solid(GameMeshRenderer& meshes, const Transform& transform, Role shape, unsigned color,
                    bool pick, bool styled = false,
                    [[maybe_unused]] const Lighting3D::Shade* shade = nullptr) {
    static constexpr Vec3 vertices[]{{-.5f, -.5f, .5f}, {.5f, -.5f, .5f},   {.5f, .5f, .5f},
                                     {-.5f, .5f, .5f},  {-.5f, -.5f, -.5f}, {.5f, -.5f, -.5f},
                                     {.5f, .5f, -.5f},  {-.5f, .5f, -.5f},  {0, .5f, 0}};
    static constexpr unsigned cube[][6]{{0, 1, 2, 0, 2, 3}, {1, 5, 6, 1, 6, 2}, {5, 4, 7, 5, 7, 6},
                                        {4, 0, 3, 4, 3, 7}, {3, 2, 6, 3, 6, 7}, {4, 5, 1, 4, 1, 0}};
    static constexpr unsigned pyramid[][3]{{0, 1, 8}, {1, 5, 8}, {5, 4, 8}, {4, 0, 8}};
    static constexpr unsigned light[]{0xcacaca, 0x999999, 0x808080, 0xeeeeee, 0xffffff, 0x666666};
    auto faceTint = [&](const auto& indices, unsigned index) {
#if !ALPHA_PS1 || ALPHA_SCENE_LIGHTING_3D
        if (shade && !pick) {
#if ALPHA_PS1
            if (shape == Role::Cube) {
                struct Face { Vec3 centre, normal; };
                static constexpr auto samples = [] {
                    std::array<Face, 6> result{};
                    for (unsigned i=0; i<6; ++i) {
                        const auto a=vertices[cube[i][0]], b=vertices[cube[i][1]], c=vertices[cube[i][2]];
                        result[i] = {light3d::mul(light3d::add(light3d::add(a,b),c),1.f/3.f),
                                     light3d::cross(light3d::sub(b,a),light3d::sub(c,a))};
                    }
                    return result;
                }();
                return shade->face(samples[index].centre,samples[index].normal,color);
            }
#endif
            return (*shade)(vertices[indices[0]], vertices[indices[1]], vertices[indices[2]], color);
        }
#endif
        return pick ? color : Alpha::Engine::detail::modulate(color, light[index]);
    };
#if ALPHA_PS1
    if (shape == Role::Cube && !styled) {
        Status result;
        if (meshes.tryBox(transform,cube,faceTint,result)) return result;
        if (meshes.outsideUnitBox(transform)) return {};
        // Project shared vertices once. The original, exact screen-space
        // test picks visible triangles even for mirrored and edge-on faces.
        static constexpr auto indices = [] {
            std::array<unsigned, 36> result{};
            for (unsigned i = 0; i < result.size(); ++i) result[i] = cube[i/6][i%6];
            return result;
        }();
        unsigned last = ~0u, tint{};
        auto sample = [&](unsigned triangle) {
            const auto face = triangle / 2;
            if (last != face) {
                last = face;
                tint = faceTint(cube[face], face);
            }
            return tint;
        };
        return meshes.draw(transform, vertices, 8, indices.data(), indices.size(), color, true, false,
                           MeshTriangleTints{sample});
    }
#endif
    auto face = [&](const auto& indices, unsigned index) {
#if !ALPHA_PS1
        if constexpr (GameLimits::dynamic && std::extent_v<std::remove_cvref_t<decltype(indices)>> == 6) {
            if (shade && !pick)
                return litFace(meshes, transform, vertices[indices[0]], vertices[indices[1]],
                               vertices[indices[5]], color, *shade);
        }
#endif
        auto tint = faceTint(indices, index);
        if (!styled)
            return meshes.draw(transform, vertices, indices, tint, true);
        struct Corner {
            float x, y, z, u, v;
        };
        auto corner = [&](unsigned i, float u, float v) {
            const auto& p = vertices[indices[i]];
            return Corner{p.x, p.y, p.z, u, v};
        };
        if constexpr (std::extent_v<std::remove_cvref_t<decltype(indices)>> == 3) {
            const Corner side[]{corner(0, 0, 1), corner(1, 1, 1), corner(2, .5f, 0)};
            static constexpr unsigned order[]{0, 1, 2};
            return meshes.draw(transform, side, order, tint, true);
        } else {
            const Corner side[]{corner(0, 0, 1), corner(1, 1, 1), corner(2, 1, 0), corner(5, 0, 0)};
            static constexpr unsigned order[]{0, 1, 2, 0, 2, 3};
            return meshes.draw(transform, side, order, tint, true);
        }
    };
    for (unsigned i = 0; i < 6; ++i) {
        if (shape == Role::Pyramid && i == 4)
            continue;
        auto result = shape == Role::Pyramid && i < 4 ? face(pyramid[i], i) : face(cube[i], i);
        if (!result)
            return result;
    }
    return {};
}

#if !ALPHA_PS1
class ModelLight {
    Vec3 light_, inverse_;

  public:
    ModelLight(const Transform& pose, const Transform& eye) {
        light_ = Basis(pose.rotation).local(Basis(eye.rotation).world({-.48f, .64f, .6f}));
        auto inverse = [](float scale) { return std::abs(scale) > 1e-8f ? 1.f / scale : 0.f; };
        inverse_ = {inverse(pose.scale.x), inverse(pose.scale.y), inverse(pose.scale.z)};
    }
    unsigned operator()(const ModelVertex& a, const ModelVertex& b, const ModelVertex& c,
                        unsigned tint) const {
        const float x = (a.nx + b.nx + c.nx) * inverse_.x;
        const float y = (a.ny + b.ny + c.ny) * inverse_.y;
        const float z = (a.nz + b.nz + c.nz) * inverse_.z;
        const float length = std::sqrt(x*x + y*y + z*z);
        if (!(length > 0)) return tint;
        const float cosine = (x * light_.x + y * light_.y + z * light_.z) / length;
        const unsigned intensity = unsigned(82 + 173 * std::min(1.f, std::abs(cosine)));
        return Alpha::Engine::detail::modulate(tint, intensity * 0x010101u);
    }
};
#endif

template<class Extra = std::nullptr_t, class Surface = std::nullptr_t>
inline Status render(Runtime& runtime, View view, Transform eye, Camera3D lens, unsigned count,
                     auto&& entry, auto& target, int selected = -1, bool pick = false,
                     GameMeshRenderer* renderer = nullptr, const std::vector<int>* selectedGroup = nullptr,
                     Extra extra = nullptr, [[maybe_unused]] const Lighting3D* lighting = nullptr,
                     [[maybe_unused]] Surface surface = nullptr) {
    auto& meshes = renderer ? *renderer : runtime.meshes();
    if (auto result = meshes.begin(view.width, view.height, eye, lens); !result)
        return result;
    constexpr bool secondary = requires { entry(0u, true); };
    for (unsigned i = 0; i < count; ++i) {
      for (unsigned pass = 0; pass < (secondary ? 2u : 1u); ++pass) {
        auto [role, transform, color, material, model] = [&] {
            if constexpr (secondary) return entry(i, pass != 0);
            else return entry(i);
        }();
#if ALPHA_PS1 && ALPHA_SCENE_ALL_RENDERED
        if (role == Role::Camera)
#else
        if (!meshShape(role))
#endif
            continue;
        if (pick)
            color = i + 1;
        else if (int(i) == selected && !material)
            color = role == Role::Model ? Alpha::Engine::detail::modulate(color, 0xffdfb0) : 0xffb453;
        else if (selectedGroup && std::ranges::find(*selectedGroup, int(i)) != selectedGroup->end() &&
                 !material)
            color = role == Role::Model ? Alpha::Engine::detail::modulate(color, 0x92d8ff) : 0x3784b8;
#if !ALPHA_PS1
        if (material && !pick)
            meshes.setSurface({.material = material}, {}, 0xffffff);
#endif
        auto draw = [&](const Lighting3D::Shade* shade) -> Status {
            if (role != Role::Model)
                return solid(meshes, transform, role, color, pick, material && !pick, shade);
            if (!model || !*model) return fail("Missing model path");
            auto loaded = runtime.resources().load<Model>(model);
            if (!loaded) return fail(loaded.error());
            const auto& geometry = **loaded;
#if !ALPHA_PS1
            if (!pick && !shade && (!material || !material->source.empty()))
                return meshes.draw(transform, geometry.vertices.data(), geometry.vertices.size(),
                                   geometry.indices.data(), geometry.indices.size(), color, false, false,
                                   ModelLight(transform, eye));
#endif
            return Alpha::Engine::detail::drawLitMesh(meshes, transform, geometry.vertices.data(),
                geometry.vertices.size(), geometry.indices.data(), geometry.indices.size(), color, false, shade);
        };
        auto result = [&]() -> Status {
#if !ALPHA_PS1 || ALPHA_SCENE_LIGHTING_3D
            if (lighting && !pick) {
                Surface3D settings;
                if constexpr (!std::is_same_v<Surface, std::nullptr_t>) settings = surface(i);
                if (!settings.valid()) return fail("Invalid 3D surface");
                if (lighting->active() || settings.baked || settings.emissive > 0) {
                    const auto shade = lighting->shade(i + 1, transform, eye.position, settings);
                    return draw(&shade);
                }
            }
#endif
            return draw(nullptr);
        }();
        if (material && !pick)
            meshes.setSurface({}, {}, 0xffffff);
        if (!result)
            return result;
      }
    }
    if constexpr (!std::is_same_v<Extra,std::nullptr_t>) {
        if (auto result = extra(meshes); !result) return result;
    }
    return meshes.submit(target);
}

struct Mesh {
    Role role;
    Transform transform;
    unsigned color;
    const Material* material{};
    const char* model{};
};

}
