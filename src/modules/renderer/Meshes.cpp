#include "Meshes.hpp"
#include <Alpha/Engine/StaticMeshLod.hpp>
#include <Alpha/Engine/FrameCapture.hpp>
#include "GraphicsPlan.hpp"
#include <atomic>
#include <bit>
#include <cmath>
#include <cstring>
#include <new>
#include <numbers>

namespace Alpha::Engine::Render {
namespace {

float dot(Vec3 a, Vec3 b) {
    return a.x*b.x + a.y*b.y + a.z*b.z;
}

bool finite(const std::array<float, 4>& row) {
    return std::ranges::all_of(row, [](float n) { return std::isfinite(n); });
}

struct StoredMesh {
    std::atomic_size_t refs{1};
    MeshData data;
    Model model;

    explicit StoredMesh(MeshData&& source) : data(std::move(source)), model{data.vertices, data.indices} {}

    static void retain(void* token) noexcept {
        static_cast<StoredMesh*>(token)->refs.fetch_add(1, std::memory_order_relaxed);
    }
    static void release(void* token) noexcept {
        auto* storage = static_cast<StoredMesh*>(token);
        if (storage->refs.fetch_sub(1, std::memory_order_acq_rel) == 1) delete storage;
    }
};

Result<Asset<Model>> publish(const MeshServices& services, MeshData&& data) {
    const auto version = services.nextResourceVersion ? services.nextResourceVersion(services.context) : 0;
    if (!version) return fail("Missing drawable resource version");
    auto* storage = new (std::nothrow) StoredMesh(std::move(data));
    if (!storage) return fail("Cannot allocate drawable storage");
    return Asset<Model>::take({Model::assetType, sizeof(Model), alignof(Model), &storage->model,
                               version, storage, StoredMesh::retain, StoredMesh::release});
}

bool sameGeometry(const Model& model, const auto& source) {
    static_assert(sizeof(ModelVertex) == 8 * sizeof(float));
    if (model.vertices.size() != source.vertices.size() || model.indices.size() != source.indices.size()) return false;
    if (model.vertices.data() == source.vertices.data() && model.indices.data() == source.indices.data()) return true;
    return !std::memcmp(model.vertices.data(), source.vertices.data(), model.vertices.size_bytes()) &&
           !std::memcmp(model.indices.data(), source.indices.data(), model.indices.size_bytes());
}

std::size_t geometryBucket(const Model& model) {
    // Sample validated geometry to keep lookup independent of triangle count.
    // A bucket hit only nominates a candidate for an exact comparison.
    auto hash = model.vertices.size() * 31 + model.indices.size();
    for (auto i : {std::size_t{}, model.vertices.size()/2, model.vertices.size()-1}) {
        const auto& v = model.vertices[i];
        for (float value : {v.x,v.y,v.z,v.u,v.v})
            hash = (hash ^ std::bit_cast<std::uint32_t>(value)) * 16777619u;
    }
    return hash ^ (hash >> 16);
}

Status validate(const Drawable& source) {
    if (source.vertices.empty() || source.indices.empty() || source.indices.size() % 3 ||
        source.vertices.size() > UINT32_MAX || source.indices.size() > UINT32_MAX)
        return fail("Drawable needs indexed triangles");
    for (const auto& v : source.vertices) {
        if (!finite({v.x, v.y, v.z, v.u}) || !finite({v.nx, v.ny, v.nz, v.v}))
            return fail("Non-finite drawable vertex");
    }
    for (std::size_t i = 0; i < source.indices.size(); i += 3) {
        const auto a = source.indices[i], b = source.indices[i + 1], c = source.indices[i + 2];
        if (std::max({a, b, c}) >= source.vertices.size()) return fail("Drawable vertex index out of range");
        if (a == b || b == c || a == c) return fail("Drawable triangle requires distinct vertices");
    }
    return {};
}

}

void Meshes::SharedGeometry::reset() {
    candidates.clear();
    aliases.clear();
}

bool Meshes::SharedGeometry::match(Active item, std::span<Active> active, std::span<const Bin> bins) {
    if (candidates.empty()) {
        std::size_t count{};
        for (const auto& bin : bins) count += bin.custom.size();
        if (count < 2) return false;
        candidates.resize(std::bit_ceil(count * 2));
    }
    const auto model = item.geometry();
    auto& hash = item.slot->second.geometryKey;
    if (!hash) hash = static_cast<unsigned>(geometryBucket(model));
    // Bound worst-case work for meshes that differ in only one vertex.
    for (unsigned attempt = 0; attempt < 4; ++attempt) {
        auto& index = candidates[(hash + attempt) & (candidates.size() - 1)];
        if (!index) {
            index = active.size() + 1;
            return false;
        }
        auto& canonical = active[index - 1];
        if (!sameGeometry(model, canonical.geometry())) continue;
        auto& alias = item.slot->second;
        if (canonical.changed && !item.changed) {
            // Reuse the existing immutable resource even if a newly changed
            // object was encountered first on another worker.
            canonical.slot->second.last = alias.last;
            canonical.changed = nullptr;
        }
        alias.index = index - 1;
        aliases.push_back(&alias);
        return true;
    }
    return false;
}

void Meshes::SharedGeometry::publish(std::span<const Asset<Model>> models) {
    for (auto* alias : aliases) {
        const auto& model = models[alias->index];
        if (alias->last.get() != model.get()) alias->last = model;
    }
}

Meshes::Group& Meshes::Bin::group(View source) {
    if (last && Less::view(last->first) == source) return last->second;
    auto it = models.lower_bound(source);
    if (it == models.end() || Less{}(source, it->first))
        it = models.try_emplace(it, Key{source.kind, std::string(source.name), source.parameter});
    last = &*it;
    return it->second;
}

void Meshes::add(std::size_t worker, std::size_t index, const MeshRenderer& mesh, const Transform& transform,
                 const MeshLod* lod, bool customProgram) {
    if (lod) {
        bins_[worker].pending.push_back({{index, transform, false, true}, &mesh, lod, customProgram});
        return;
    }
    bins_[worker].group({Kind::File, mesh.model.path}).push_back({index, transform});
}

Status Meshes::add(std::size_t worker, std::size_t index, std::uint64_t objectId,
                   const Drawable& drawable, const Transform& transform) {
    if (drawable.empty()) return {};
    const bool screen = drawable.space == "screen";
    if (!screen && drawable.space != "world") return fail("Drawable space must be screen or world");
    const bool shape = !drawable.shape.empty(), file = !drawable.model.path.empty();
    const bool custom = !drawable.vertices.empty() || !drawable.indices.empty();
    if (shape + file + custom != 1) return fail("Drawable expects one geometry source");
    if (!finite({drawable.width, drawable.height, drawable.depth, transform.position.z}) ||
        drawable.width <= 0 || drawable.height <= 0 || drawable.depth <= 0)
        return fail("Drawable needs positive finite dimensions and a finite Z position");

    View key{Kind::Custom, {}, objectId};
    if (file) key = {Kind::File, drawable.model.path};
    if (shape) {
        const bool fixed = drawable.shape == "quad" || drawable.shape == "cube";
        key = {Kind::Primitive, drawable.shape, fixed ? 0u : drawable.segments};
    }
    auto scaled = transform;
    scaled.scale.x *= drawable.width;
    scaled.scale.y *= drawable.height;
    scaled.scale.z *= drawable.depth;
    auto& bin = bins_[worker];
    const Instance instance{index, scaled, screen};
    if (!custom) {
        bin.group(key).push_back(instance);
        return {};
    }
    // Workers only read the previous frame's cache. Mutations are deferred
    // to prepare(), once all workers have submitted their instances.
    const auto it = cache_.find(key);
    auto* cached = it == cache_.end() ? nullptr : &*it;
    if (cached && cached->second.last && sameGeometry(*cached->second.last, drawable))
        bin.custom.push_back({instance, objectId, cached, {}});
    else {
        if (auto status = validate(drawable); !status) return status;
        auto& item = bin.custom.emplace_back(instance, objectId, cached);
        item.changed.emplace(drawable.vertices, drawable.indices);
    }
    return {};
}

Status Meshes::resolve(const MeshServices& services, Snapshot& scene, std::span<const ScenePass> passes) {
    auto status = prepare(services, scene, passes, {});
    reset();
    return status;
}

void Meshes::reset() {
    gpuVisibility_ = false;
    lighting_.clear();
    for (auto& bin : bins_) {
        bin.last = nullptr;
        bin.pending.clear();
        bin.custom.clear();
        for (auto& [_, group] : bin.models) group.clear();
    }
}

bool Meshes::visible(const Quad& quad) const noexcept {
    return (quad.visibility & views_.mask(quad.pass)) &&
           (!culled_ || !quad.world() || quad.shader || quad.mesh->stream || std::isfinite(quad.mesh->minimumAspect));
}

void Meshes::filter(Snapshot& scene) const {
    if (!culled_) return views_.filter(scene);
    for (auto& shard : scene.shards)
        std::erase_if(shard.quads, [&](const Quad& quad) { return !visible(quad); });
}

// Called once per source revision on the same job as model loading. Keep file
// access and reduction out of the camera-dependent projection/selection loop.
Status Meshes::Levels::prepare(const MeshServices& services, const Model& model, const MeshBounds& bounds,
                              Kind kind, std::uint64_t epoch) {
    const StaticMeshLod source(model.vertices, model.indices);
    if (kind == Kind::File && prefix.empty()) prefix = source.prefix();
    auto count = model.indices.size();
    const auto levels = kind == Kind::File ? StaticMeshLod::importedLevels : 2u;
    for (unsigned level=1; level<=levels; ++level) {
        auto& asset = assets[level-1];
        if (kind == Kind::File) {
            // Legacy files, absent levels and broken optional assets retain
            // the nearest finer level. They must never break the source.
            auto loaded = MeshRef{StaticMeshLod::path(prefix,level)}.load(services.assets);
            if (loaded && (*loaded)->indices.size() < count && !(*loaded)->indices.empty() &&
                (*loaded)->indices.size()%3 == 0 && !(*loaded)->vertices.empty() &&
                (*loaded)->vertices.size() <= model.vertices.size())
                asset = std::move(*loaded);
            else asset = {};
        } else {
            // Procedural primitives have no import stage.
            auto data = source.simplify<MeshData>({bounds.center(), bounds.half(), bounds.valid()}, level);
            if (data.indices.empty() || data.indices.size() >= count) continue;
            auto result = publish(services, std::move(data));
            if (!result) return std::unexpected(std::move(result).error());
            asset = std::move(*result);
        }
        if (asset) count = asset->indices.size();
    }
    checked = epoch;
    return {};
}

// A homogeneous LOD costs one direct draw. Mixed distant L2/L3 geometry
// needs a second opaque sort after depth ordering. Probe adjacent objects
// throughout a large group using the bounds already computed by project().
bool Meshes::Batch::mixedSkyline(std::span<const MeshDraw> meshes, float distance) const noexcept {
    constexpr unsigned pairs = 32;
    static_assert(MeshVisibility::automaticInstances >= 2 * pairs);
    unsigned changes{};
    for (unsigned i = 0; i < pairs; ++i) {
        const auto index = i * (instances.size() / pairs);
        if (instances[index].small == instances[index+1].small) continue;
        const auto& a = meshes[offset + index];
        const auto& b = meshes[offset + index + 1];
        if (a.rowW[3] >= distance * 9 && b.rowW[3] >= distance * 9 && a.rowW[3] != b.rowW[3] &&
            std::isfinite(a.minimumAspect) && std::isfinite(b.minimumAspect)) ++changes;
    }
    return changes >= pairs / 4;
}

void Meshes::optimize(Snapshot& scene, const RenderQuality& q, const RenderFrame* frame) {
    const auto* trace = FrameCapture::world(frame);
    if (q.occlusion) {
        occlusion_.begin();
        for (const auto& batch : batches_) {
            const auto& slot = active_[batch.model].slot->second;
            if (slot.shell == MeshShell::None) continue;
            for (const auto& instance : batch.instances) {
                const auto& quad = scene.shards[batch.worker].quads[instance.index];
                if ((quad.visibility & views_.mask(quad.pass)) && lighting_.solid(batch.worker,quad.id))
                    occlusion_.occluder(quad, slot.shell == MeshShell::Rectangle, slot.bounds.center(), slot.bounds.half());
            }
        }
    }
    const VisibilityGrid* grid{};
    for (const auto& batch : batches_) {
        auto& [key, slot] = *active_[batch.model].slot;
        const bool simplify = q.autoLod && slot.levels;
        if (batch.gpuPlan) {
            auto& items = scene.shards[batch.worker].quads;
            const auto& first = items[batch.instances.front().index];
            // Materials have now resolved. A changed shader or a custom stream
            // can move vertices, so only defer complete built-in opaque groups.
            if (std::ranges::all_of(batch.instances, [&](const Instance& entry) {
                const auto& item = items[entry.index];
                return !entry.screen && !entry.manualLod && !item.shader && !item.mesh->stream &&
                    !item.overlayWindow && item.renderTexture == UINT32_MAX && item.blend == MaterialBlend::Opaque &&
                    item.state == RasterState{} && item.pass == first.pass && item.visibility == first.visibility &&
                    (!autoVisibility_ || (item.texture == first.texture && item.filter == first.filter));
            })) {
                if (scene.visibility.empty()) {
                    scene.visibility.reserve(scene.meshes.size() / MeshVisibility::minimumInstances);
                    if (q.occlusion) grid = occlusion_.exportGrid(scene.visibilityGrid);
                }
                const auto* depth = grid && grid->matches(first.pass, first.visibility) ? grid : nullptr;
                // Shards of one model become interleaved after the depth sort.
                // Share their plan so worker boundaries never split the draw.
                auto& saved = active_[batch.model].visibility;
                if (saved != UINT32_MAX && scene.visibility[saved].grid == depth) {
                    for (const auto& entry : batch.instances) items[entry.index].gpuVisibility = &scene.visibility[saved];
                    continue;
                }
                saved = static_cast<std::uint32_t>(scene.visibility.size());
                auto& plan = scene.visibility.emplace_back();
                plan.center = slot.bounds.center();
                plan.half = slot.bounds.half();
                plan.grid = depth;
                if (simplify) {
                    static_assert(StaticMeshLod::importedLevels == std::tuple_size_v<decltype(plan.levels)>);
                    for (unsigned i = 0; i < plan.levels.size(); ++i) {
                        auto& asset = slot.levels->assets[i];
                        if (!asset) continue;
                        const auto index = (i + 1) * active_.size() + batch.model;
                        if (index >= scene.models.size()) scene.models.resize(index + 1);
                        if (!scene.models[index]) scene.models[index] = asset;
                        plan.levels[i] = &scene.models[index];
                        plan.lodDistance = q.lodDistance;
                    }
                }
                for (const auto& entry : batch.instances) items[entry.index].gpuVisibility = &plan;
                continue;
            }
            if (!autoVisibility_) for (auto& entry : batch.instances) {
                auto& mesh = *items[entry.index].mesh;
                mesh.minimumAspect = slot.bounds.minimumAspect(mesh, &entry.small);
            }
        }
        if (!q.occlusion && !simplify) continue;
        std::array<const Asset<Model>*, StaticMeshLod::importedLevels> resolved{};
        for (const auto& instance : batch.instances) {
            auto& quad = scene.shards[batch.worker].quads[instance.index];
            auto& mesh = *quad.mesh;
            if (instance.screen || quad.shader || mesh.stream || !(quad.visibility & views_.mask(quad.pass))) continue;
            if (!std::isfinite(mesh.minimumAspect)) {
                culled_ = true;
                continue;
            }
            if (q.occlusion && occlusion_.hidden(quad, slot.bounds)) {
                // Keep the source for shadow casting until lighting is resolved.
                mesh.minimumAspect = std::numeric_limits<float>::infinity();
                culled_ = true;
                continue;
            }
            if (!simplify || instance.manualLod) continue;
            auto level = StaticMeshLod::level(quad.z, q.lodDistance);
            if (level >= 2) {
                const bool skyline = slot.levels->assets[2] && quad.z >= q.lodDistance * 9 && instance.small;
                level = skyline ? 3u : 2u;
            }
            while (level && !slot.levels->assets[level-1]) --level;
            if (!level) continue;
            auto& retained = resolved[level - 1];
            if (!retained) {
                // prepare reserves every LOD before publishing any model pointer.
                const auto index = level * active_.size() + batch.model;
                if (index >= scene.models.size()) scene.models.resize(index+1);
                auto& model = scene.models[index];
                if (!model) model = slot.levels->assets[level-1];
                retained = &model;
            }
            mesh.model = retained;
            if (trace) trace->report({quad.id, 0, 0, int(level)});
        }
    }
}

Status Meshes::finish(const Host& host, Snapshot& scene, const RenderQuality& q, bool accepted,
                      const BakedLighting3D* bake) {
    Status status{};
    if (accepted && (q.autoLod || q.occlusion || gpuVisibility_)) optimize(scene, q, host.frame);
    if (accepted && q.advanced()) {
        status = lighting_.finish(scene, host, q, [&](auto visit) {
            for (const auto& batch : batches_) {
                auto& items = scene.shards[batch.worker].quads;
                const auto& bounds = active_[batch.model].slot->second.bounds;
                for (const auto& [index, transform, screen, manualLod, small] : batch.instances) {
                    auto& quad = items[index];
                    if (screen || !(quad.visibility & views_.mask(quad.pass))) continue;
                    visit(batch.worker, quad, transform, bounds, **quad.mesh->model, projections_.camera(quad.pass).eye);
                }
            }
        },bake);
    }
    reset();
    return status;
}

Status Meshes::prepare(const MeshServices& services, Snapshot& scene, std::span<const ScenePass> passes, const RenderQuality& q) {
    culled_ = false;
    scene.groupInstances = q.batchInstances;
    const auto* choice = views_.primary();
    const auto viewport = services.frame ? services.frame->meshViewport : RenderFrame::MeshViewport{};
    const auto* trace = FrameCapture::world(services.frame);
    const bool hasMeshes = std::ranges::any_of(bins_, [](const Bin& b) { return !b.empty(); });
    projections_.resolve(views_, passes, choice, hasMeshes, viewport);
    const bool cullBounds = hasMeshes && viewport == RenderFrame::MeshViewport{} && !lighting_.hasShadowSources();
    active_.clear();
    batches_.clear();
    shared_.reset();
    std::size_t total = 0;
    for (std::size_t w = 0; w < bins_.size(); ++w) {
        auto& bin = bins_[w];
        for (const auto& item : bin.pending) {
            auto& quad = scene.shards[w].quads[item.instance.index];
            const auto& camera = projections_.camera(quad.pass);
            const auto& transform = item.instance.transform;
            if (item.lod->radius && cullBounds && !item.customProgram) {
                const auto p = transform.position;
                const Vec3 delta{p.x - camera.eye.x, p.y - camera.eye.y, p.z - camera.eye.z};
                // The final aspect ratio is not known until submission. Only
                // test depth and the vertical sides before loading the asset.
                const Vec3 projected{0, dot(camera.axes[1], delta) * camera.focal, -dot(camera.axes[2], delta)};
                if (!item.lod->visible(transform, projected, camera.focal, 0, 1)) {
                    // Preserve material binding indices until filter().
                    quad.visibility = 0;
                    culled_ = true;
                    continue;
                }
            }
            const auto& selected = item.lod->select(item.renderer->model, transform, camera.eye, camera.focal);
            if (trace) trace->report({quad.id, 0, 0, &selected == &item.lod->distant ? 2 :
                                                   &selected == &item.lod->medium ? 1 : 0});
            bin.group({Kind::File, selected.path}).push_back(item.instance);
        }
        std::erase_if(bin.models, [](const auto& entry) { return entry.second.empty(); });
        for (auto& [key, group] : bin.models) {
            auto it = cache_.try_emplace(key).first;
            auto& slot = it->second;
            if (!std::exchange(slot.active, true)) {
                slot.index = active_.size();
                active_.push_back({&*it, nullptr});
            }
            if (q.autoLod && !active_[slot.index].automatic)
                active_[slot.index].automatic = std::ranges::any_of(group, [](const Instance& instance) {
                    return !instance.manualLod && !instance.screen;
                });
            batches_.push_back({w, total, slot.index, group});
            total += group.size();
        }
        for (auto& custom : bin.custom) {
            auto* entry = custom.cached;
            if (!entry) entry = &*cache_.try_emplace(Key{Kind::Custom, {}, custom.id}).first;
            auto& slot = entry->second;
            if (!std::exchange(slot.active, true)) {
                const Active item{entry, custom.changed ? &*custom.changed : nullptr};
                if (item.changed) slot.geometryKey = 0;
                if (!q.batchInstances || !shared_.match(item, active_, bins_)) {
                    slot.index = active_.size();
                    active_.push_back(item);
                } else custom.changed.reset();
            }
            batches_.push_back({w, total++, slot.index, {&custom.instance,1}});
        }
    }
    if (cache_.size() != active_.size() + shared_.aliases.size())
        std::erase_if(cache_, [](const auto& entry) { return !entry.second.active; });
    for (const auto& item : active_) item.slot->second.active = false;
    for (auto* alias : shared_.aliases) alias->active = false;
    if (q.autoLod) scene.models.reserve(active_.size() * (1 + StaticMeshLod::importedLevels));
    scene.models.resize(active_.size());
    scene.meshes.resize(total);
    scene.visibility.clear();
    const auto minimum = autoVisibility_ ? MeshVisibility::automaticInstances : MeshVisibility::minimumInstances;
    gpuVisibility_ = gpuVisibility_ && total >= minimum;
    scene.irradiance.clear();
    if (!total) return {};
    auto loadModel = [&](std::size_t i) noexcept -> Status {
        auto& [key, slot] = *active_[i].slot;
        const auto& path = key.name;
        if (key.kind != Kind::File) {
            if (auto* changed = active_[i].changed) {
                auto asset = publish(services, std::move(*changed));
                if (!asset) return std::unexpected(std::move(asset).error());
                slot.last = std::move(*asset);
            } else if (!slot.last) {
                auto data = Render::primitive(path, static_cast<std::uint32_t>(key.parameter));
                if (!data) return std::unexpected(std::move(data).error());
                auto asset = publish(services, std::move(*data));
                if (!asset) return std::unexpected(std::move(asset).error());
                slot.last = std::move(*asset);
            }
            scene.models[i] = slot.last;
            return {};
        }
        if (path.empty()) return fail("MeshRenderer needs a model path");
        const auto epoch = services.assets.revision();
        if (epoch && epoch == slot.checked) {
            scene.models[i] = slot.last;
            return {};
        }
        auto model = AssetRefView<Model>{path}.load(services.assets);
        if (!model) {
            if (!slot.last) return fail("MeshRenderer " + path + ": " + model.error());
            if (slot.diagnostic != model.error()) {
                slot.diagnostic = model.error();
                const auto text = "MeshRenderer " + path + ": " + slot.diagnostic;
                services.log(services.context, text.c_str());
            }
        } else {
            slot.last = std::move(*model);
            slot.checked = epoch;
            slot.diagnostic.clear();
        }
        scene.models[i] = slot.last;
        return {};
    };
    auto load = [&](std::size_t i) noexcept -> Status {
        if (auto result = loadModel(i); !result) return result;
        auto& [key, slot] = *active_[i].slot;
        if (!active_[i].automatic) slot.levels.reset();
        if (!slot.boundsModel || slot.boundsModel != slot.last.handle()) {
            slot.levels.reset();
            slot.bounds.update(*slot.last);
            slot.shell = key.kind == Kind::Custom || !slot.bounds.valid() ? MeshShell::None :
                meshShell(*slot.last, slot.bounds.center(), slot.bounds.half());
            slot.boundsModel = slot.last.handle();
        }
        if (active_[i].automatic && slot.bounds.valid() && slot.last->indices.size() >= StaticMeshLod::minimumIndices &&
            (!slot.levels || slot.levels->checked != slot.checked)) {
            if (!slot.levels) slot.levels = std::make_unique<Levels>();
            if (auto result = slot.levels->prepare(services,*slot.last,slot.bounds,key.kind,slot.checked); !result) {
                slot.levels.reset();
                return result;
            }
        }
        return {};
    };
    // In a warm procedural scene only the frame's resource handles change.
    // Avoid a worker barrier (and bouncing the reference counters between
    // cores) when there is no I/O, reduction or geometry publication to do.
    const auto cached = [](const Active& item) {
        const auto& [key, slot] = *item.slot;
        return key.kind != Kind::File && !item.changed && !item.automatic &&
               slot.boundsModel && slot.boundsModel == slot.last.handle();
    };
    if (active_.size() == 1 || std::ranges::all_of(active_, cached)) {
        for (std::size_t i = 0; i < active_.size(); ++i)
            if (auto result = load(i); !result) return result;
    } else if (auto result = services.jobs.parallelFor(active_.size(), load, 1); !result) return result;
    shared_.publish(scene.models);
    auto forEachMesh = [&](auto visit) {
        for (const auto& batch : batches_) {
            const auto& items = scene.shards[batch.worker].quads;
            const auto& bounds = active_[batch.model].slot->second.bounds;
            for (const auto& [index,transform,screen,manualLod,small] : batch.instances)
                if (!screen) visit(batch.worker,items[index],transform,bounds);
        }
    };
    if (auto status=lighting_.prepare(unsigned(passes.size()),[&](unsigned i){return views_.mask(i);},forEachMesh,q.advanced());
        !status) return status;
    const bool sampleFaces = lighting_.enabled() && !q.advanced();
    if (sampleFaces) scene.irradiance.resize(total);
    auto project = [&](std::size_t i) noexcept -> Status {
        auto& batch = batches_[i];
        auto& items = scene.shards[batch.worker].quads;
        auto out = batch.offset;
        const auto& slot = active_[batch.model].slot->second;
        const bool skyline = slot.levels && slot.levels->assets[2];
        batch.gpuPlan = gpuVisibility_ && slot.bounds.valid() && batch.instances.size() >= minimum &&
                        (!autoVisibility_ || (skyline && slot.levels->assets[1]));
        const bool deferBounds = batch.gpuPlan && !autoVisibility_;
        const bool sharedBasis = !deferBounds && slot.bounds.valid() && slot.bounds.centered() &&
                                 viewport == RenderFrame::MeshViewport{} && projections_.cameras.empty();
        MeshBounds::Radii radii{};
        const MeshDraw* basis{};
        for (auto& [index, transform, screen, manualLod, small] : batch.instances) {
            auto euler = transform.rotation;
            const auto scale = transform.scale;
            const auto p = transform.position;
            auto& mesh = scene.meshes[out++];
            if (screen) {
                euler.z = -euler.z;
                const auto axes = SceneProjection::rotation(euler);
                mesh = {&scene.models[batch.model],
                        {axes[0].x * scale.x, axes[1].x * scale.y, axes[2].x * scale.z, p.x},
                        {-axes[0].y * scale.x, -axes[1].y * scale.y, -axes[2].y * scale.z, p.y},
                        {0, 0, 0, 1}, true};
                if (!finite(mesh.rowX) || !finite(mesh.rowY)) return fail("Non-finite screen transform");
                items[index].mesh = &mesh;
                items[index].z = p.z;
                continue;
            }
            const auto& [camera, eye, focal] = projections_.camera(items[index].pass);
            if (focal == 0) return fail("Camera3D verticalFov must be between 0 and 180 degrees");
            const Vec3 delta{p.x - eye.x, p.y - eye.y, p.z - eye.z};
            const bool identity = !euler.x && !euler.y && !euler.z;
            const bool reuse = sharedBasis && identity && scale.x == 1 && scale.y == 1 && scale.z == 1;
            if (reuse && basis) {
                mesh = {basis->model, basis->rowX, basis->rowY, basis->rowW};
                mesh.rowX[3] = dot(camera[0], delta) * focal;
                mesh.rowY[3] = dot(camera[1], delta) * -focal;
                mesh.rowW[3] = -dot(camera[2], delta);
                if (!std::isfinite(mesh.rowX[3]) || !std::isfinite(mesh.rowY[3]) || !std::isfinite(mesh.rowW[3]))
                    return fail("Non-finite 3D transform or camera projection");
            } else if (identity) {
                auto row = [&](Vec3 axis, float factor) {
                    return std::array{axis.x * scale.x * factor, axis.y * scale.y * factor,
                                      axis.z * scale.z * factor, dot(axis, delta) * factor};
                };
                mesh = {&scene.models[batch.model], row(camera[0], focal), row(camera[1], -focal), row(camera[2], -1)};
            } else {
                const auto axes = SceneProjection::rotation(euler);
                auto row = [&](Vec3 axis, float factor) {
                    return std::array{dot(axis, axes[0]) * scale.x * factor, dot(axis, axes[1]) * scale.y * factor,
                                      dot(axis, axes[2]) * scale.z * factor, dot(axis, delta) * factor};
                };
                mesh = {&scene.models[batch.model], row(camera[0], focal), row(camera[1], -focal), row(camera[2], -1)};
            }
            if (viewport != RenderFrame::MeshViewport{}) {
                for (unsigned i = 0; i < 4; ++i) {
                    mesh.rowX[i] = mesh.rowX[i] * viewport.scale + mesh.rowW[i] * viewport.x;
                    mesh.rowY[i] = mesh.rowY[i] * viewport.scale + mesh.rowW[i] * viewport.y;
                }
            }
            if (!reuse || !basis) {
                if (!finite(mesh.rowX) || !finite(mesh.rowY) || !finite(mesh.rowW))
                    return fail("Non-finite 3D transform or camera projection");
                if (reuse) {
                    basis = &mesh;
                    radii = slot.bounds.radii(mesh);
                }
            }
            items[index].mesh = &mesh;
            if (reuse)
                mesh.minimumAspect = radii.aspect({mesh.rowX[3],mesh.rowY[3],mesh.rowW[3]}, skyline ? &small : nullptr);
            else if (!deferBounds) mesh.minimumAspect = slot.bounds.minimumAspect(mesh, skyline ? &small : nullptr);
            items[index].z = mesh.rowW[3];
            if (sampleFaces && std::isfinite(mesh.minimumAspect))
                lighting_.apply(batch.worker,items[index],transform,eye,
                                active_[batch.model].slot->second.bounds,scene.irradiance[out-1]);
        }
        if (batch.gpuPlan && autoVisibility_) batch.gpuPlan = batch.mixedSkyline(scene.meshes, q.lodDistance);
        return {};
    };
    if (batches_.size() == 1 || (!sampleFaces && total <= 128)) {
        for (std::size_t i = 0; i < batches_.size(); ++i)
            if (auto result = project(i); !result) return result;
        return {};
    }
    return services.jobs.parallelFor(batches_.size(), project);
}

}
