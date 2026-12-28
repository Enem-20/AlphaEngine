#include "Meshes.hpp"
#include "GraphicsPlan.hpp"
#include <atomic>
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

bool sameGeometry(const Model& model, const Drawable& source) {
    static_assert(sizeof(ModelVertex) == 8 * sizeof(float));
    return model.vertices.size() == source.vertices.size() && model.indices.size() == source.indices.size() &&
           !std::memcmp(model.vertices.data(), source.vertices.data(), model.vertices.size_bytes()) &&
           !std::memcmp(model.indices.data(), source.indices.data(), model.indices.size_bytes());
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


Meshes::Group& Meshes::Bin::group(View source) {
    auto it = models.lower_bound(source);
    if (it == models.end() || Less{}(source, it->first))
        it = models.try_emplace(it, Key{source.kind, std::string(source.name), source.parameter});
    return it->second;
}

void Meshes::add(std::size_t worker, std::size_t index, const MeshRenderer& mesh, const Transform& transform, const MeshLod* lod) {
    if (lod) {
        bins_[worker].pending.push_back({{index, transform}, &mesh, lod});
        return;
    }
    bins_[worker].group({Kind::File, mesh.model.path}).instances.push_back({index, transform});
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
    auto& group = bins_[worker].group(key);
    if (custom && group.instances.empty()) {
        const auto& previous = std::as_const(cache_);
        const auto it = previous.find(key);
        if (it == previous.end() || !it->second.last || !sameGeometry(*it->second.last, drawable)) {
            if (auto status = validate(drawable); !status) return status;
            group.changed.emplace(drawable.vertices, drawable.indices);
        }
    }
    auto scaled = transform;
    scaled.scale.x *= drawable.width;
    scaled.scale.y *= drawable.height;
    scaled.scale.z *= drawable.depth;
    group.instances.push_back({index, scaled, screen});
    return {};
}

Status Meshes::resolve(const MeshServices& services, Snapshot& scene, std::span<const ScenePass> passes) {
    auto status = prepare(services, scene, passes);
    lighting_.clear();
    for (auto& bin : bins_) {
        bin.pending.clear();
        for (auto& [_, group] : bin.models) {
            group.instances.clear();
            group.changed.reset();
        }
    }
    return status;
}

Status Meshes::prepare(const MeshServices& services, Snapshot& scene, std::span<const ScenePass> passes) {
    const auto* choice = views_.primary();
    const auto viewport = services.frame ? services.frame->meshViewport : RenderFrame::MeshViewport{};
    const bool hasMeshes = std::ranges::any_of(bins_, [](const Bin& b) { return !b.models.empty() || !b.pending.empty(); });
    projections_.resolve(views_, passes, choice, hasMeshes, viewport);
    active_.clear();
    batches_.clear();
    std::size_t total = 0;
    for (std::size_t w = 0; w < bins_.size(); ++w) {
        auto& bin = bins_[w];
        for (const auto& item : bin.pending) {
            const auto& camera = projections_.camera(scene.shards[w].quads[item.instance.index].pass);
            const auto& selected = item.lod->select(item.renderer->model, item.instance.transform.position, camera.eye);
            bin.group({Kind::File, selected.path}).instances.push_back(item.instance);
        }
        std::erase_if(bin.models, [](const auto& entry) { return entry.second.instances.empty(); });
        for (auto& [key, group] : bin.models) {
            auto it = cache_.try_emplace(key).first;
            auto& slot = it->second;
            if (!std::exchange(slot.active, true)) {
                slot.index = active_.size();
                active_.push_back({&*it, group.changed ? &*group.changed : nullptr});
            }
            batches_.push_back({w, total, slot.index, &group.instances});
            total += group.instances.size();
        }
    }
    std::erase_if(cache_, [](const auto& entry) { return !entry.second.active; });
    for (const auto& item : active_) item.slot->second.active = false;
    scene.models.resize(active_.size());
    scene.meshes.resize(total);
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
        auto model = services.assets.load<Model>(path);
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
        auto& slot = active_[i].slot->second;
        if (!slot.boundsVersion || slot.boundsVersion != slot.last.version()) {
            slot.bounds.update(*slot.last);
            slot.boundsVersion = slot.last.version();
        }
        return {};
    };
    auto loaded = active_.size() == 1 ? load(0) : services.jobs.parallelFor(active_.size(), load, 1);
    if (!loaded) return loaded;
    auto forEachMesh = [&](auto visit) {
        for (const auto& batch : batches_) {
            const auto& items = scene.shards[batch.worker].quads;
            const auto& bounds = active_[batch.model].slot->second.bounds;
            for (const auto& [index,transform,screen] : *batch.instances)
                if (!screen) visit(batch.worker,items[index],transform,bounds);
        }
    };
    if (auto status=lighting_.prepare(unsigned(passes.size()),[&](unsigned i){return views_.mask(i);},forEachMesh);
        !status) return status;
    if (lighting_.enabled()) scene.irradiance.resize(total);
    auto project = [&](std::size_t i) noexcept -> Status {
        const auto& batch = batches_[i];
        auto& items = scene.shards[batch.worker].quads;
        auto out = batch.offset;
        for (const auto& [index, transform, screen] : *batch.instances) {
            auto euler = transform.rotation;
            if (screen) euler.z = -euler.z;
            const auto axes = SceneProjection::rotation(euler);
            const auto scale = transform.scale;
            const auto p = transform.position;
            auto& mesh = scene.meshes[out++];
            if (screen) {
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
            auto row = [&](Vec3 axis, float factor) {
                return std::array{dot(axis, axes[0]) * scale.x * factor, dot(axis, axes[1]) * scale.y * factor,
                                  dot(axis, axes[2]) * scale.z * factor, dot(axis, delta) * factor};
            };
            mesh = {&scene.models[batch.model], row(camera[0], focal), row(camera[1], -focal), row(camera[2], -1)};
            if (viewport != RenderFrame::MeshViewport{}) {
                for (unsigned i = 0; i < 4; ++i) {
                    mesh.rowX[i] = mesh.rowX[i] * viewport.scale + mesh.rowW[i] * viewport.x;
                    mesh.rowY[i] = mesh.rowY[i] * viewport.scale + mesh.rowW[i] * viewport.y;
                }
            }
            if (!finite(mesh.rowX) || !finite(mesh.rowY) || !finite(mesh.rowW))
                return fail("Non-finite 3D transform or camera projection");
            items[index].mesh = &mesh;
            mesh.minimumAspect = active_[batch.model].slot->second.bounds.minimumAspect(mesh);
            items[index].z = mesh.rowW[3];
            if (lighting_.enabled() && std::isfinite(mesh.minimumAspect))
                lighting_.apply(batch.worker,items[index],transform,eye,
                                active_[batch.model].slot->second.bounds,scene.irradiance[out-1]);
        }
        return {};
    };
    return batches_.size() == 1 ? project(0) : services.jobs.parallelFor(batches_.size(), project);
}

}
