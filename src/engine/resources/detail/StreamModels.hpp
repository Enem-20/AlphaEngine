#pragma once

#include <Alpha/Engine/detail/AssetTransfers.hpp>
#include <Alpha/Engine/RuntimeResources.hpp>
#include <type_traits>

namespace Alpha::Engine::detail {

#if ALPHA_PACKED_GAME && __has_include(<Alpha/Engine/GameMaterials.hpp>)
// Borrowed view over a complete verified transfer. Material and mesh decoders
// consume the same streams as the synchronous cache miss path.
struct StreamPayload {
    const unsigned char* data;
    unsigned length, cursor{};
    unsigned position() const { return cursor; }
    unsigned size() const { return length; }
    Result<unsigned> read(void* output, unsigned bytes) {
        if (bytes > length - cursor) return fail("Truncated streamed asset");
        std::memcpy(output, data + cursor, bytes);
        cursor += bytes;
        return bytes;
    }
};

inline const char* streamFile(const WorldAsset& asset) {
    const char* file{};
    if (asset.kind == WorldAssetKind::Texture) {
        auto status = GameMaterials::resolve(asset.path, [&]<class Page>(const char* path) -> Status {
            file = path;
            return {};
        });
        if (!status) return nullptr;
    } else {
        auto status = GameMaterials::resolveModel(
            asset.path, [&]<unsigned V, unsigned I>(const char* path) -> Result<Asset<Model>> {
                if (asset.bytes == V * sizeof(ModelVertex) + I * sizeof(std::uint32_t)) file = path;
                return Asset<Model>{};
            });
        if (!status) return nullptr;
    }
    return file;
}

struct StreamFiles {
    std::span<const WorldAsset> assets;
    auto size() const { return assets.size(); }
    WorldRegion operator[](unsigned i) const { return {streamFile(assets[i])}; }
};

// One decoder for the entire model catalogue. The allocation is owned by
// the same ref-counted snapshot as the spans, so evicting a region does
// not invalidate renderer snapshots still used by previous frames.
struct StreamMesh {
    RegionBuffer bytes;
    Model model;
};

inline Result<Asset<Model>> streamedModel(SceneResources::State& state, StreamPayload& input, unsigned vertices,
                                          unsigned indices) {
    std::uint32_t header[3];
    const auto size = input.size();
    if (size != 12ull + vertices * sizeof(ModelVertex) + indices * sizeof(std::uint32_t) ||
        !input.read(header, sizeof(header)) || header[0] != 0x314f4d41 || header[1] != vertices || header[2] != indices)
        return fail("Invalid packed world model header");
    bool valid = false;
    auto result = PackedResources::capture<Model, StreamMesh>(state, [&](StreamMesh& storage) {
        if (storage.bytes.allocate(size - 12) && input.read(storage.bytes.data, size - 12)) {
            auto* points = reinterpret_cast<const ModelVertex*>(storage.bytes.data);
            auto* order = reinterpret_cast<const std::uint32_t*>(storage.bytes.data + vertices * sizeof(ModelVertex));
            storage.model = {{points, vertices}, {order, indices}};
            valid = true;
            for (auto index : storage.model.indices)
                if (index >= vertices) {
                    valid = false;
                    break;
                }
        }
        return &storage.model;
    });
    if (!result) return fail(result.error());
    if (!valid) return fail("Invalid or oversized streamed model");
    return result;
}
#endif

// Only the I/O job accesses a borrowed transfer buffer. Cache mutation is
// deferred until completion, after cancellation and size checks. A runtime
// resource binding remains safe to release after the world has shut down.
template <class RuntimeType> class StreamModels {
    using Resources = decltype(std::declval<RuntimeType&>().resources());
    Resources resources_;
#if ALPHA_PACKED_GAME && __has_include(<Alpha/Engine/GameMaterials.hpp>)
    RuntimeType* runtime_{};
    const WorldAsset* first_{};
    RegionBuffer files_, buffer_;
    WorldReader reader_;
    bool issued_{};

    const RegionRecord& record(const WorldAsset& asset) const {
        return reinterpret_cast<const RegionRecord*>(files_.data)[&asset - first_];
    }

    Status publish(const WorldAsset& asset) {
        StreamPayload input{buffer_.data, record(asset).bytes};
        return resources_.access(asset.path, [&](const auto& lease, const char* key) -> Status {
            auto& state = PackedResources::storage(lease);
            return state.locked([&](SceneCache& cache) -> Status {
                if (asset.kind == WorldAssetKind::Texture) {
                    return GameMaterials::resolve(key, [&]<class Page>(const char* path) -> Status {
                        if (cache.contains(path)) return {};
                        if (Page::capacity > asset.bytes / 4) return fail("Texture changed. Rebuild world");
                        auto handle = cache.template emplace<Page>(path);
                        if (!handle) return fail(handle.error());
                        auto decoded = cache.get(*handle)->decode(input);
                        if (!decoded) (void)cache.remove(path);
                        return decoded;
                    });
                }
                if (cache.contains(key)) return {};
                auto model = GameMaterials::resolveModel(
                    key, [&]<unsigned V, unsigned I>(const char*) { return streamedModel(state, input, V, I); });
                if (!model) return fail(model.error());
                auto added = cache.add(key, *model);
                if (!added) return fail(added.error());
                return {};
            });
        });
    }

    Status issue(const WorldAsset& asset) {
#if ALPHA_PS1
        if (!reader_.available()) return {};
#endif
        const auto& file = record(asset);
        if (!buffer_.allocate(file.allocation())) return fail("World transfer memory exhausted");
        auto status = reader_.begin(*runtime_, streamFile(asset), file, buffer_.data);
        if (!status)
            buffer_.clear();
        else
            issued_ = true;
        return status;
    }

  public:
    Status bind(RuntimeType& runtime, const WorldAssetPlan& plan) {
        if (plan.assets.empty() || plan.assets.size() > plan.ramBudget / sizeof(RegionRecord))
            return fail("World asset index exceeds RAM budget");
        for (const auto& a : plan.assets)
            if (!streamFile(a)) return fail("Unknown or stale packed world asset. Rebuild world");
        if (!files_.allocate(unsigned(plan.assets.size() * sizeof(RegionRecord))))
            return fail("Cannot allocate world asset index");
        auto* files = reinterpret_cast<RegionRecord*>(files_.data);
        for (unsigned i = 0; i < plan.assets.size(); ++i)
            ::new (files + i) RegionRecord{};
        if (auto status = reader_.index(runtime, StreamFiles{plan.assets}, files); !status) {
            files_.clear();
            return status;
        }
        resources_ = runtime.resources();
        runtime_ = &runtime;
        first_ = plan.assets.data();
        return {};
    }
    unsigned scratch(const WorldAsset& asset) const { return record(asset).allocation(); }
#if !ALPHA_PS1 || (ALPHA_SCENE_WORLD && ALPHA_SCENE_MESH_LOD)
    Status attach(void* context, bool(*request)(void*, const char*)) {
        return resources_.access("world", [&](const auto& lease, const char*) -> Status {
            return PackedResources::storage(lease).locked([&](SceneCache& cache) -> Status {
                auto h = cache.template emplace<DetailRequests>(DetailRequests::name, context, request);
                if (!h) return fail(h.error());
                return {};
            });
        });
    }
    void detach() {
        (void)resources_.access("world", [&](const auto& lease, const char*) -> Status {
            return PackedResources::storage(lease).locked([](SceneCache& cache) {
                return cache.remove(DetailRequests::name);
            });
        });
    }
#endif
    Status begin(const WorldAsset& asset) { return issue(asset); }
    Result<bool> poll(const WorldAsset& asset, bool cancel) {
        if (!issued_) {
            if (cancel) return true;
            if (auto status = issue(asset); !status) return fail(status.error());
            return false;
        }
        auto done = reader_.poll(record(asset), buffer_.data, cancel);
        if (!done || !*done) return done;
        auto result = cancel ? Status{} : publish(asset);
        buffer_.clear();
        issued_ = false;
        if (!result) return fail(result.error());
        return true;
    }
    void finish() {
        reader_.finish();
        buffer_.clear();
        issued_ = false;
    }
    void close() {
        finish();
        files_.clear();
        runtime_ = nullptr;
    }
    Status release(const WorldAsset& asset) {
        return resources_.releaseCached(asset.kind == WorldAssetKind::Texture ? streamFile(asset) : asset.path);
    }
#elif !ALPHA_PACKED_GAME
    RuntimeType* runtime_{};
    std::future<Status> job_;

  public:
    Status bind(RuntimeType& runtime, const WorldAssetPlan&) {
        runtime_ = &runtime;
        resources_ = runtime.resources();
        return {};
    }
    Status begin(const WorldAsset& asset) {
        job_ = runtime_->jobs().submit([resources = resources_, asset]() -> Status {
            if (asset.kind == WorldAssetKind::Texture) {
                auto image = resources.template load<Texture>(asset.path);
                if (!image) return fail(image.error());
                if ((*image)->pixels.size() > asset.bytes) return fail("Texture changed. Rebuild world");
            } else {
                auto model = resources.template load<Model>(asset.path);
                if (!model) return fail(model.error());
                if ((*model)->vertices.size_bytes() + (*model)->indices.size_bytes() > asset.bytes)
                    return fail("Model changed. Rebuild world");
            }
            return {};
        });
        if (!job_.valid()) return fail("Cannot schedule world asset");
        return {};
    }
    Result<bool> poll(const WorldAsset&, bool) {
        if (job_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
        if (auto result = job_.get(); !result) return fail(result.error());
        return true;
    }
    void finish() {
        if (job_.valid()) job_.wait();
        job_ = {};
    }
    void close() {
        finish();
        runtime_ = nullptr;
    }
    Status release(const WorldAsset& asset) { return resources_.unload(asset.path); }
#else
  public:
    Status bind(RuntimeType&, const WorldAssetPlan&) {
        return fail("World assets require a generated game asset catalog");
    }
    Status begin(const WorldAsset&) { return fail("Missing asset catalog"); }
    Result<bool> poll(const WorldAsset&, bool) { return fail("Missing asset catalog"); }
    void finish() {}
    void close() {}
    Status release(const WorldAsset&) { return {}; }
#endif
};
} // namespace Alpha::Engine::detail
