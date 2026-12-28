#include "core/World.hpp"
#include <Registry.hpp>

#include <algorithm>
#include <new>

namespace Alpha::Engine {
namespace detail {

namespace {
using Registry = ResourceManagementDetail::Registry;
using Record = ResourceManagementDetail::Resource;

struct Snapshot {
    std::atomic_size_t refs{1};
    std::shared_ptr<Library> library;
    const AssetLoader& loader;
    DecodedAsset asset;
    std::uint64_t version{};

    Snapshot(const LoaderEntry& entry) : library(entry.library), loader(*entry.loader) {}
    ~Snapshot() { if (asset.destroy) asset.destroy(asset.owner); }

    static void retain(void* ptr) noexcept {
        static_cast<Snapshot*>(ptr)->refs.fetch_add(1, std::memory_order_relaxed);
    }
    static void release(void* ptr) noexcept {
        auto* self = static_cast<Snapshot*>(ptr);
        if (self->refs.fetch_sub(1, std::memory_order_acq_rel) == 1) delete self;
    }
    AssetView view() noexcept {
        retain(this);
        return {loader.type, loader.size, loader.alignment, asset.data, version, this, retain, release};
    }
};

struct Pending {
    std::string path;
    std::uint64_t source;
    std::atomic_bool ready{};
    Snapshot* result{};
    std::string error;

    Pending(std::string_view name, std::uint64_t version) : path(name), source(version) {}
    ~Pending() { if (result) Snapshot::release(result); }

    Result<AssetView> wait() {
        if (!ready.load(std::memory_order_acquire)) ready.wait(false, std::memory_order_acquire);
        if (!result) return fail(error);
        return result->view();
    }
};

std::string extension(std::string_view path) {
    const auto dot = path.find_last_of("./\\");
    if (dot == path.npos || path[dot] != '.') return {};
    std::string key(path.substr(dot));
    for (auto& ch : key)
        if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
    return key;
}

Result<std::string> resourceFormat(std::string_view path) {
    if (path.empty() || path.find('\0') != path.npos) return fail("Invalid resource path");
    const auto base = path.substr(path.find_last_of("/\\") + 1);
    if (base.empty() || base == "." || base == "..") return fail("Invalid resource path");
    const auto dot = base.rfind('.');
    if (!dot || dot == base.npos) return {};
    auto ext = extension(base);
    if (ext.find_first_not_of(".abcdefghijklmnopqrstuvwxyz0123456789_-") != ext.npos)
        return fail("Invalid resource format");
#if ALPHA_DOCUMENT_FORMATS
    return fileFormat("data" + ext);
#else
    if (ext == ".asav" || ext == ".bin" || ext == ".sav") return {};
    return fail("Unsupported resource format: " + ext);
#endif
}

std::string normalized(std::string_view path) {
    std::string key;
    while (!path.empty()) {
#ifdef _WIN32
        const auto end = path.find_first_of("/\\");
#else
        const auto end = path.find('/');
#endif
        const auto part = path.substr(0, end);
        if (!part.empty() && part != ".") {
            if (!key.empty()) key += '/';
            key.append(part);
        }
        if (end == path.npos) break;
        path.remove_prefix(end + 1);
    }
    return key;
}
}

struct AssetCache {
    Registry index;

    static Registry::Key key(std::string_view path) {
        return {hash_string("DecodedAsset"), hash_string(path)};
    }

    static Pending* entry(const Registry::Record& record) {
        return record ? static_cast<Pending*>(record->getResource().get()) : nullptr;
    }

    Result<AssetView> decode(const LoaderEntry& decoder, ResourceRegistry& registry, std::string_view path,
                             Registry::Key id, Registry::Record before,
                             const char* data, std::size_t size, std::uint64_t source) {
        if (auto* old = entry(before)) {
            if (old->path != path) return fail("Asset path hash collision");
            if (old->source == source) return old->wait();
        }

        auto pending = std::make_shared<Pending>(path, source);
        auto record = std::make_shared<Record>(pending, typeid(Pending), Record::Saver{});
        if (!index.replace(id, before, record)) {
            auto winner = index.get(id);
            if (auto* other = entry(winner)) {
                if (other->path != path) return fail("Asset path hash collision");
                if (other->source == source) return other->wait();
            }
        }
        before.reset();
        auto snapshot = std::make_unique<Snapshot>(decoder);
        char error[512]{};
        auto& asset = snapshot->asset;
        asset.context.memory = &registry.memory;
        if (decoder.loader->decode(reinterpret_cast<const std::byte*>(data), size, &asset,
                                   error, sizeof(error)) && asset.data && asset.owner && asset.destroy) {
            asset.context = {};
            snapshot->version = registry.nextVersion();
            pending->result = snapshot.release();
        } else {
            if (asset.context.retryable) index.replace(id, record, {});
            error[sizeof(error) - 1] = 0;
            pending->error = std::string(path) + ": " + (*error ? error : "Invalid loader result");
        }
        pending->ready.store(true, std::memory_order_release);
        pending->ready.notify_all();
        return pending->wait();
    }
};

Result<std::optional<ResourceSlot>> ResourceRegistry::prepare(const Plugin* old, const std::shared_ptr<Plugin>& next) {
    const auto involved = [](const Plugin* p) {
        return p && (p->api->resources || p->api->loaderCount);
    };
    if (!involved(old) && !involved(next.get())) return std::nullopt;
    auto slot = slots_.ownerView();
    if (old) {
        std::erase_if(slot.decoders, [&](const auto& item) { return item.second.library == old->library; });
    }
    if ((old && old->api->resources) || (next && next->api->resources)) {
        slot.provider = next;
        for (auto& [_, decoder] : slot.decoders) decoder.cache = std::make_shared<AssetCache>();
    }
    if (next) {
        for (const auto& loader : std::span(next->api->loaders, next->api->loaderCount)) {
            if (!loader.type || !*loader.type || !loader.decode || !loader.size || !loader.alignment ||
                !loader.extension || loader.extension[0] != '.' || !loader.extension[1] ||
                std::strpbrk(loader.extension + 1, "./\\"))
                return fail("Invalid asset loader descriptor");
            auto ext = extension(loader.extension);
            LoaderEntry entry{&loader, next->library, std::make_shared<AssetCache>()};
            if (!slot.decoders.emplace(ext, std::move(entry)).second)
                return fail("Duplicate asset loader: " + ext);
        }
    }
    return slot;
}

struct Reader {
    ResourceRegistry& registry;
    std::shared_ptr<const ResourceSlot> slot;
    Plugin* plugin{};

    explicit Reader(ResourceRegistry& r) noexcept
        : registry(r), slot(r.slots_.read()), plugin(slot->provider.get()) {}

    Status read(const char* path, Receive receive, void* context) const noexcept {
        if (!plugin) return fail("No resource provider loaded");
        const auto* api = plugin->api->resources;
        if (api->readChecked) {
            char error[512];
            error[0] = 0;
            if (api->readChecked(plugin->state, path, receive, context, error, sizeof(error))) return {};
            error[sizeof(error) - 1] = 0;
            if (*error) return fail(std::string(path ? path : "") + ": " + error);
        } else if (api->read(plugin->state, path, receive, context)) return {};
        return fail(std::string("Cannot read resource: ") + (path ? path : ""));
    }

    const LoaderEntry* find(std::string_view path) const {
        if (!plugin) return nullptr;
        const auto& decoders = slot->decoders;
        auto found = decoders.find(extension(path));
        return found == decoders.end() ? nullptr : &found->second;
    }

    Result<AssetView> load(const char* path, const char* expectedType) const {
        if (!plugin) return fail("No resource provider loaded");
        if (!path || !*path) return fail("Empty asset path");
        const auto* decoder = find(path);
        if (!decoder) return fail(std::string("No asset loader for ") + path);
        if (expectedType && std::string_view(expectedType) != decoder->loader->type)
            return fail(std::string("Expected asset type ") + expectedType + ", got " + decoder->loader->type);
        struct Request {
            const LoaderEntry& decoder;
            ResourceRegistry& registry;
            std::string path;
            Registry::Key id = AssetCache::key(path);
            Registry::Record before = decoder.cache->index.get(id);
            Result<AssetView> result{};
        } request{*decoder, registry, normalized(path)};
        auto receive = [](void* ptr, const char* bytes, std::size_t size, std::uint64_t version) noexcept {
            auto& r = *static_cast<Request*>(ptr);
            if (r.result && !r.result->token && version && (bytes || !size))
                r.result = r.decoder.cache->decode(r.decoder, r.registry, r.path, r.id,
                                                   std::move(r.before), bytes, size, version);
        };
        if (auto status = read(path, receive, &request); !status) {
            if (request.result && request.result->release) request.result->release(request.result->token);
            return std::unexpected(std::move(status).error());
        }
        if (request.result && !request.result->token) return fail(std::string("Cannot read asset: ") + path);
        return std::move(request.result);
    }
};

bool readResource(void* context, const char* path, Receive receive, void* user) noexcept {
    return Reader(static_cast<World*>(context)->resources).read(path, receive, user).has_value();
}

std::uint64_t assetEpoch(void* context) noexcept {
    return static_cast<World*>(context)->resources.revision();
}

const AssetSchema* assetSchema(const AssetView* view) noexcept {
    if (!view || !view->token || view->release != Snapshot::release) return nullptr;
    const auto& asset = static_cast<const Snapshot*>(view->token)->asset;
    return asset.data == view->data ? asset.schema : nullptr;
}

bool loadAsset(void* context, const char* path, const char* expectedType,
               AssetView* out, char* error, std::size_t capacity) noexcept {
    if (!out) return false;
    auto view = Reader(static_cast<World*>(context)->resources).load(path, expectedType);
    if (!view) return assetError(error, capacity, view.error());
    *out = *view;
    return true;
}

void ResourceRegistry::poll([[maybe_unused]] bool enabled, bool policyChanged) {
    slots_.collect();
#ifndef ALPHA_DISABLE_HOT_RELOAD
    const auto* provider = slots_.ownerView().provider.get();
    if (enabled && provider && (!provider->api->resources->changed ||
        provider->api->resources->changed(provider->state))) policyChanged = true;
#endif
    if (policyChanged) invalidate();
}

void ResourceRegistry::publish(ResourceSlot slot) {
    slots_.publish(std::move(slot));
    invalidate();
}

}

detail::NativeResources::NativeResources(World& world)
    : world_(&world), memory_(world.config.resourceMemory), binding(world.resources.cache.bind()), jobs(&world.jobs) {}

detail::NativeResources::Lease detail::NativeResources::acquire(const SceneResources::Storage& state) const {
    return {state, std::make_shared<Reader>(world_->resources)};
}

Result<std::string> detail::NativeResources::localRoot(const Lease& lease) {
    return lease.reader->registry.assetRoot;
}

std::string detail::NativeResources::archivePath(const Lease& lease) {
    return lease.reader->registry.assetRoot + "/GAME.PAK";
}

const ResourceMemory& detail::NativeResources::allocator(const Reader& reader) noexcept {
    return reader.registry.memory;
}

std::uint64_t detail::NativeResources::revision(const SceneResources::State& state) const noexcept {
    return world_->resources.revision() + state.revision;
}

std::uint64_t detail::NativeResources::epoch(void* context) noexcept {
    auto& source = *static_cast<NativeResources*>(context);
    SceneResources::Guard guard(source.binding);
    return guard ? assetEpoch(source.world_) : ~std::uint64_t{};
}

bool detail::NativeResources::observe(void* context, const char* path, const char* type, AssetView* output,
                                      char* error, std::size_t capacity) noexcept {
    auto& source = *static_cast<NativeResources*>(context);
    SceneResources::Guard guard(source.binding);
    if (!guard) return assetError(error, capacity, "Resource service unavailable");
    return loadAsset(source.world_, path, type, output, error, capacity);
}

Result<AssetView> detail::NativeResources::readView(const Reader& reader, const char* path, const char* type) {
    return reader.load(path, type);
}

Result<std::uint64_t> detail::NativeResources::readBytes(const Lease& lease, const char* path, std::string& bytes) {
    struct Request {
        std::string& bytes;
        std::uint64_t version{};
    } request{bytes};
    auto copy = [](void* context, const char* data, std::size_t size, std::uint64_t version) noexcept {
        auto& out = *static_cast<Request*>(context);
        if (size && !data) return;
        if (size) out.bytes.assign(data, size);
        out.version = version;
    };
    if (auto status = lease.reader->read(path, copy, &request); !status) return fail(status.error());
    if (!request.version) return fail(std::string("Cannot read resource: ") + path);
    return request.version;
}

namespace {
Status invalidate(const detail::Reader& reader, const std::string& path) {
    auto* p = reader.plugin;
    if (!p) return fail("No resource provider loaded");
    if (path.find('\0') != path.npos) return fail("Invalid resource path");
    const auto* loader = reader.find(path);
    const auto name = loader ? detail::normalized(path) : std::string{};
    const auto id = detail::AssetCache::key(name);
    const auto before = loader ? loader->cache->index.get(id) : nullptr;
    const auto* resources = p->api->resources;
    if (resources->invalidateChecked) {
        if (!resources->invalidateChecked(p->state, path.c_str()))
            return fail("Cannot invalidate resource: " + path);
    } else {
        resources->invalidate(p->state, path.c_str());
    }
    if (before && detail::AssetCache::entry(before)->path == name)
        loader->cache->index.replace(id, before, {});
    reader.registry.invalidate();
    return {};
}
}

Status detail::NativeResources::invalidate(const Lease& lease, const char* path) {
    return Alpha::Engine::invalidate(*lease.reader, path);
}

Status detail::NativeResources::readValue(const detail::Reader& reader, const std::string& path,
                                   Decode decode, void* output) {
    if (!reader.plugin) return fail("No resource provider loaded");
    auto format = detail::resourceFormat(path);
    if (!format) return std::unexpected(std::move(format).error());

    struct Request {
        Decode decode;
        void* output;
        std::string_view format;
        bool received = false;
        Status status;
    } request{decode, output, *format};
    auto receive = [](void* context, const char* bytes, std::size_t size, std::uint64_t version) noexcept {
        auto& r = *static_cast<Request*>(context);
        if (r.received || !version || (!bytes && size)) return;
        r.received = true;
        std::string_view data{bytes ? bytes : "", size};
        if (r.format.empty()) {
            auto payload = detail::savePayload(data);
            if (!payload) {
                r.status = std::unexpected(std::move(payload).error());
                return;
            }
            data = *payload;
        }
        r.decode(r.output, data, r.format);
    };
    if (auto status = reader.read(path.c_str(), receive, &request); !status) return status;
    if (!request.received) return fail("Cannot read resource: " + path);
    return std::move(request.status);
}

namespace {
Status writeEncoded(const detail::Reader& reader, const std::string& path,
                    std::string_view bytes, bool document) {
    const auto* plugin = reader.plugin;
    if (!plugin) return fail("No resource provider loaded");
    if (!plugin->api->resources->writablePath)
        return fail("Read-only resource provider");
    struct Request {
        std::string_view bytes;
        bool document;
        std::optional<Status> result;
    } request{bytes, document};
    auto store = [](void* context, const std::filesystem::path::value_type* file) noexcept {
        auto& r = *static_cast<Request*>(context);
        if (r.result || !file) return false;
        r.result = r.document ? writeDocumentFile(file, r.bytes) : writeSaveFile(file, r.bytes);
        return r.result->has_value();
    };
    const bool written = plugin->api->resources->writablePath(plugin->state, path.c_str(), store, &request);
    if (request.result && !*request.result) return std::move(*request.result);
    if (!written || !request.result) return fail("Cannot write resource: " + path);

    auto result = invalidate(reader, path);
    detail::Reader active(reader.registry);
    if (active.plugin && active.plugin != plugin) {
        if (auto status = invalidate(active, path); !status) return status;
    }
    return result;
}

}

Result<detail::NativeResources::Snapshot> detail::NativeResources::snapshot(
        const std::string& path, Encode encode, const void* input) {
    auto format = detail::resourceFormat(path);
    if (!format) return std::unexpected(std::move(format).error());
    auto bytes = encode(input, *format);
    if (!bytes) return std::unexpected(std::move(bytes).error());
    return Snapshot{std::move(*bytes), !format->empty()};
}

Status detail::NativeResources::writeValue(const detail::Reader& reader, const std::string& path,
                                           Encode encode, const void* input) {
    auto data = snapshot(path, encode, input);
    if (!data) return std::unexpected(std::move(data).error());
    return writeEncoded(reader, path, data->bytes, data->document);
}

Status detail::NativeResources::writeGraph(const Lease& lease, const char* key, const Snapshot& data) {
    return writeEncoded(*lease.reader, key, data.bytes, data.document);
}

}
