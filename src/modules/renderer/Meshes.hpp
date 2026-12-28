#pragma once

#include "RenderTypes.hpp"
#include "Primitives.hpp"
#include "SceneViews.hpp"
#include <Alpha/Engine/Drawable.hpp>
#include <Alpha/Engine/MeshRenderer.hpp>
#include <Alpha/Contracts/RenderFrame.hpp>
#include <map>
#include <optional>

namespace Alpha::Engine::Render {

struct ScenePass;
struct MeshServices {
    AssetReader assets;
    JobService jobs;
    void* context;
    decltype(Host::nextResourceVersion) nextResourceVersion;
    decltype(Host::log) log;
    const RenderFrame* frame;

    MeshServices(const Host& host) noexcept : assets(host.resources()), jobs(host.jobs), context(host.context),
        nextResourceVersion(host.nextResourceVersion), log(host.log), frame(host.frame) {}
};

class Meshes {
    SceneViews views_;
    enum class Kind { File, Primitive, Custom };
    template<class Name> struct Source {
        Kind kind;
        Name name;
        std::uint64_t parameter{};
        auto operator<=>(const Source&) const = default;
    };
    using Key = Source<std::string>;
    using View = Source<std::string_view>;
    struct Less {
        using is_transparent = void;
        static View view(const auto& source) { return {source.kind, source.name, source.parameter}; }
        bool operator()(const auto& a, const auto& b) const { return view(a) < view(b); }
    };
    struct Instance { std::size_t index; Transform transform; bool screen{}; };
    struct Group {
        std::vector<Instance> instances;
        std::optional<MeshData> changed;
    };
    struct alignas(64) Bin {
        std::map<Key, Group, Less> models;
        Group& group(View source);
    };
    struct ModelSlot {
        Asset<Model> last;
        std::uint64_t checked{};
        std::string diagnostic;
        std::size_t index{};
        bool active{};
    };
    using Cache = std::map<Key, ModelSlot, Less>;
    struct Active {
        Cache::value_type* slot;
        MeshData* changed;
    };
    struct Batch {
        std::size_t worker, offset, model;
        const std::vector<Instance>* instances;
    };
    std::vector<Bin> bins_;
    Cache cache_;
    std::vector<Active> active_;
    std::vector<Batch> batches_;

    Status prepare(const MeshServices&, Snapshot&, std::span<const ScenePass>);
public:
    explicit Meshes(std::size_t workers) : views_(workers), bins_(workers) {}
    void camera(std::size_t worker, std::uint64_t id, const Camera3D& lens, const Transform& transform, CameraView view = {}) {
        views_.submit(worker, {id, lens, transform, view});
    }
    void filter(Snapshot& scene) const { views_.filter(scene); }
    void primitive(std::size_t worker, std::size_t index, std::string_view shape, const Transform& transform) {
        bins_[worker].group({Kind::Primitive, shape, 0}).instances.push_back({index, transform});
    }
    void add(std::size_t worker, std::size_t index, const MeshRenderer&, const Transform&);
    [[nodiscard]] Status add(std::size_t worker, std::size_t index, std::uint64_t objectId,
                             const Drawable&, const Transform&);
    Status resolve(const MeshServices&, Snapshot&, std::span<const ScenePass> = {});
};

}
