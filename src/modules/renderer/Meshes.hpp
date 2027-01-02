#pragma once

#include "RenderTypes.hpp"
#include "Primitives.hpp"
#include "SceneProjection.hpp"
#include "MeshLighting.hpp"
#include "MeshOcclusion.hpp"
#include "MeshShell.hpp"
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
    bool gpuVisibility_{};
    bool autoVisibility_{};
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
    struct Instance { std::size_t index; Transform transform; bool screen{}, manualLod{}, small{}; };
    struct PendingLod {
        Instance instance;
        const MeshRenderer* renderer;
        const MeshLod* lod;
        bool customProgram;
    };
    struct Levels {
        std::array<Asset<Model>,StaticMeshLod::importedLevels> assets;
        std::string prefix;
        std::uint64_t checked{};

        Status prepare(const MeshServices&, const Model&, const MeshBounds&, Kind, std::uint64_t);
    };
    struct ModelSlot {
        std::unique_ptr<Levels> levels;
        Asset<Model> last;
        MeshBounds bounds;
        MeshHandle boundsModel{};
        std::uint64_t checked{};
        std::string diagnostic;
        std::size_t index{};
        bool active{};
        MeshShell shell{};
        // A candidate key only. A hit still needs exact geometry equality.
        unsigned geometryKey{};
    };
    using Cache = std::map<Key, ModelSlot, Less>;
    // Custom geometry is keyed by object ID. Keep a linear queue per worker
    // so migrating an object between workers never moves a map node or a
    // one-element instance vector. Cache nodes are stable through insertion.
    struct Custom {
        Instance instance;
        std::uint64_t id;
        Cache::value_type* cached;
        std::optional<MeshData> changed;
    };
    using Group = std::vector<Instance>;
    struct alignas(64) Bin {
        std::vector<PendingLod> pending;
        std::vector<Custom> custom;
        std::map<Key, Group, Less> models;
        decltype(models)::value_type* last{};
        Group& group(View source);
        bool empty() const { return pending.empty() && custom.empty() && models.empty(); }
    };
    struct Active {
        Cache::value_type* slot;
        MeshData* changed;
        bool automatic{};
        std::uint32_t visibility{UINT32_MAX};

        Model geometry() const {
            return changed ? Model{changed->vertices, changed->indices} : *slot->second.last;
        }
    };
    // Reuse scratch capacity across frames. Only custom meshes need a content
    // lookup, since file and primitive sources are already keyed by geometry.
    struct SharedGeometry {
        std::vector<std::size_t> candidates;
        std::vector<ModelSlot*> aliases;

        void reset();
        bool match(Active item, std::span<Active> active, std::span<const Bin> bins);
        void publish(std::span<const Asset<Model>> models);
    } shared_;
    struct Batch {
        std::size_t worker, offset, model;
        std::span<Instance> instances;
        bool gpuPlan{};
        bool mixedSkyline(std::span<const MeshDraw> meshes, float distance) const noexcept;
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
    const SceneViews::Camera* camera(std::uint64_t id) const noexcept { return views_.find(id); }
    // A second camera needs independent projection, culling and LOD, but
    // shares model storage and any pending changes to procedural geometry.
    void repeatView(std::size_t worker, std::size_t offset) {
        auto& bin = bins_[worker];
        auto duplicate = [offset](auto& source, auto copy) {
            const auto count = source.size();
            source.reserve(count * 2);
            for (std::size_t i = 0; i < count; ++i) source.push_back(copy(source[i], offset));
        };
        for (auto& [_, group] : bin.models)
            duplicate(group, [](Instance item, std::size_t delta) { item.index += delta; return item; });
        duplicate(bin.pending, [](PendingLod item, std::size_t delta) {
            item.instance.index += delta;
            return item;
        });
        duplicate(bin.custom, [](const Custom& item, std::size_t delta) {
            auto instance = item.instance;
            instance.index += delta;
            return Custom{instance, item.id, item.cached, {}};
        });
    }
    void filter(Snapshot& scene) const;
    bool visible(const Quad& quad) const noexcept;
    void primitive(std::size_t worker, std::size_t index, std::string_view shape, const Transform& transform) {
        bins_[worker].group({Kind::Primitive, shape, 0}).push_back({index, transform});
    }
    void add(std::size_t worker, std::size_t index, const MeshRenderer&, const Transform&, const MeshLod* = nullptr,
             bool customProgram = false);
    [[nodiscard]] Status add(std::size_t worker, std::size_t index, std::uint64_t objectId,
                             const Drawable&, const Transform&);
    // Retain the batch-to-object mapping until material programs have been assigned.
    Status begin(const MeshServices& services, Snapshot& scene, std::span<const ScenePass> passes, const RenderQuality& q,
                 GpuVisibility gpuVisibility = GpuVisibility::Off) {
        autoVisibility_ = gpuVisibility == GpuVisibility::Auto;
        gpuVisibility_ = gpuVisibility != GpuVisibility::Off && !q.advanced() && !(services.frame && services.frame->capture)
                      && (!autoVisibility_ || (q.autoLod && q.batchInstances && !q.occlusion));
        return prepare(services, scene, passes, q);
    }
    Status finish(const Host&, Snapshot&, const RenderQuality&, bool accepted,const BakedLighting3D* bake=nullptr);
    Status resolve(const MeshServices&, Snapshot&, std::span<const ScenePass> = {});
};

}
