#pragma once

#include "RenderTypes.hpp"
#include "Primitives.hpp"
#include "SceneProjection.hpp"
#include "MeshLighting.hpp"
#include "MeshOcclusion.hpp"
#include <Alpha/Engine/Drawable.hpp>
#include <Alpha/Engine/MeshRenderer.hpp>
#include <Alpha/Engine/MeshLod.hpp>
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
    MeshLighting lighting_;
    MeshOcclusion occlusion_;
    bool culled_{};
    SceneProjections projections_;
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
    struct Instance { std::size_t index; Transform transform; bool screen{}, manualLod{}; };
    struct Group {
        std::vector<Instance> instances;
        std::optional<MeshData> changed;
    };
    struct PendingLod {
        Instance instance;
        const MeshRenderer* renderer;
        const MeshLod* lod;
        bool customProgram;
    };
    struct alignas(64) Bin {
        std::vector<PendingLod> pending;
        std::map<Key, Group, Less> models;
        Group& group(View source);
    };
    struct Levels {
        std::array<Asset<Model>,2> assets;
        std::string prefix;
        std::uint64_t checked{};

        Status prepare(const MeshServices&, const Model&, const MeshBounds&, Kind, std::uint64_t);
    };
    struct ModelSlot {
        std::unique_ptr<Levels> levels;
        Asset<Model> last;
        MeshBounds bounds;
        std::uint64_t boundsVersion{};
        std::uint64_t checked{};
        std::string diagnostic;
        std::size_t index{};
        bool active{};
    };
    using Cache = std::map<Key, ModelSlot, Less>;
    struct Active {
        Cache::value_type* slot;
        MeshData* changed;
        bool automatic{};
    };
    struct Batch {
        std::size_t worker, offset, model;
        const std::vector<Instance>* instances;
    };
    std::vector<Bin> bins_;
    Cache cache_;
    std::vector<Active> active_;
    std::vector<Batch> batches_;

    void reset();
    void optimize(Snapshot&, const RenderQuality&, const RenderFrame*);
    Status prepare(const MeshServices&, Snapshot&, std::span<const ScenePass>, const RenderQuality&);
public:
    const SceneProjections& projections() const noexcept { return projections_; }
    explicit Meshes(std::size_t workers) : views_(workers), lighting_(workers), bins_(workers) {}
    void lighting(std::size_t worker,const auto& object,bool geometry) {
        lighting_.collect(worker,object,geometry);
    }
    void camera(std::size_t worker, std::uint64_t id, const Camera3D& lens, const Transform& transform, CameraView view = {}) {
        views_.submit(worker, {id, lens, transform, view});
    }
    void filter(Snapshot& scene) const;
    bool visible(const Quad& quad) const noexcept;
    void primitive(std::size_t worker, std::size_t index, std::string_view shape, const Transform& transform) {
        bins_[worker].group({Kind::Primitive, shape, 0}).instances.push_back({index, transform});
    }
    void add(std::size_t worker, std::size_t index, const MeshRenderer&, const Transform&, const MeshLod* = nullptr,
             bool customProgram = false);
    [[nodiscard]] Status add(std::size_t worker, std::size_t index, std::uint64_t objectId,
                             const Drawable&, const Transform&);
    // Retain the batch-to-object mapping until material programs have been assigned.
    Status begin(const MeshServices& services, Snapshot& scene, std::span<const ScenePass> passes, const RenderQuality& q) {
        return prepare(services, scene, passes, q);
    }
    Status finish(const Host&, Snapshot&, const RenderQuality&, bool accepted);
    Status resolve(const MeshServices&, Snapshot&, std::span<const ScenePass> = {});
};

}
