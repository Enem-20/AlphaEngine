#pragma once

#include <Alpha/Engine/Shared.hpp>
#if !ALPHA_PS1
#include <optional>
#endif
#if ALPHA_PACKED_GAME
#include <Alpha/Engine/detail/PackedResources.hpp>
#else
#include <Alpha/Engine/detail/NativeResources.hpp>
#endif

namespace Alpha::Engine {
namespace acoustics { struct Library; }
namespace detail { class WorldReader; template<class, bool> class StreamModels; }
#if ALPHA_PACKED_GAME && (!ALPHA_PS1 || (ALPHA_SCENE_WORLD && ALPHA_SCENE_MESH_LOD))
namespace detail {
// One scene-local registration, owned by the active world and never serialized.
struct DetailRequests {
    static constexpr const char* name = ":world/detail";
    void* context;
    bool (*request)(void*, const char*);
};
}
#endif
#if __has_include(<string>)
struct Resource {
    std::string bytes;
    std::uint64_t version{};
};
#endif

#if ALPHA_PACKED_GAME
namespace gameplay {
#endif

template<class T> class ValueWatch;

class RuntimeResources {
    friend class detail::WorldReader;
    friend struct acoustics::Library;
    template<class, bool> friend class Alpha::Engine::detail::StreamModels;
    template<class> friend class ValueWatch;
#if ALPHA_PACKED_GAME
    using Backend = detail::PackedResources;
#else
    using Backend = detail::NativeResources;
#endif
    using Lease = Backend::Lease;
    using Scene = detail::SceneResources;
    using Cache = detail::SceneCache;
    template<class T>
    using Stored = std::conditional_t<Backend::readThrough && Backend::template asset<T>, Asset<T>,
                   std::conditional_t<Backend::readThrough && Backend::template graph<T>, Backend::Pin<T>, T>>;
    using Version = unsigned long long;
    Backend backend_;

#if __has_include(<string>)
    static Result<Resource> readBytes(const Lease& lease, const char* key) {
        Resource result;
        auto version = Backend::readBytes(lease, key, result.bytes);
        if (!version) return fail(version.error());
        result.version = *version;
        return result;
    }
#endif

    template<class Fn>
    auto access(const auto& path, Fn&& fn) const {
        return detail::resourcePath<Backend::readThrough>(path, [&](const char* key) -> decltype(fn(std::declval<const Lease&>(), key)) {
            Scene::Guard guard(backend_.binding);
            if (!guard) return fail("Resource service unavailable");
            return fn(backend_.acquire(guard.state), key);
        });
    }

    template<class Fn>
    auto schedule(auto&& path, Fn&& fn) const {
#if ALPHA_PS1
        return GameJobs{}.submit([&] { return access(path, fn); });
#else
        using Output = decltype(fn(std::declval<const Lease&>(), static_cast<const char*>(nullptr)));
        Scene::Guard guard(backend_.binding);
        if (!guard) return Backend::template unavailable<Output>();
        auto key = detail::resourcePath<Backend::readThrough>(path, [&](const char* name) -> Result<std::string> {
            if constexpr (std::is_same_v<decltype(path), std::string&&>) return std::move(path);
            else return std::string(name);
        });
        return backend_.jobs->submit([source = backend_.acquire(guard.state), key = std::move(key),
                                      fn = std::move(fn)]() mutable -> Output {
            auto lease = std::move(source);
            if (!key) return fail(key.error());
            return fn(lease, key->c_str());
        });
#endif
    }

    template<class T, class Store>
    static Result<T> readValue(const Lease& lease, const char* key) {
        auto& state = Store::storage(lease);
        auto cached = [&](Cache& cache) -> Result<T> {
            auto existing = cache.load<T>(key);
            if (!existing) return fail(existing.error());
            if constexpr (std::is_copy_constructible_v<T>) return **existing;
            else return fail("Resource requires a handle");
        };
        if constexpr (Store::readThrough) {
            return state.locked([&](Cache& cache) -> Result<T> {
                if (cache.contains(key)) return cached(cache);
                auto value = Store::template read<T>(lease, key);
                if (!value) return fail(value.error());
                if constexpr (std::is_nothrow_move_constructible_v<T> && std::is_copy_constructible_v<T>) {
                    auto handle = cache.emplace<T>(key, static_cast<T&&>(*value));
                    if (!handle) return fail(handle.error());
                    return *cache.get(*handle);
                } else return static_cast<T&&>(*value);
            });
        } else {
#if !ALPHA_PS1
            auto value = state.locked([&](Cache& cache) -> std::optional<Result<T>> {
                if (cache.contains(key)) return cached(cache);
                return {};
            });
            if (value) return std::move(*value);
#endif
            return Store::template read<T>(lease, key);
        }
    }

    template<class T, bool Shared, class Store = Backend>
    static auto read(const Lease& lease, const char* key) {
        if constexpr (Store::template asset<T>) {
            return Store::template readAsset<T>(lease, key);
        } else if constexpr (requires(T& asset, GameAssets& archive) { asset.load(archive, key); }) {
            return Store::storage(lease).locked([&](Cache& cache) {
                auto asset = Store::template readPacked<T>(lease, cache, key);
                if constexpr (!Shared) return asset;
                else {
                    using Output = Result<typename Store::template Pin<T>>;
                    if (!asset) return Output(fail(asset.error()));
                    return Store::template pin<T>(lease, T(**asset));
                }
            });
        } else if constexpr (Store::template graph<T>) {
            return Store::template readGraph<T, Shared>(lease, key);
        } else if constexpr (Shared) {
            auto value = readValue<T, Store>(lease, key);
            if (!value) return Result<typename Store::template Pin<T>>(fail(value.error()));
            return Store::template pin<T>(lease, static_cast<T&&>(*value));
        } else return readValue<T, Store>(lease, key);
    }

    template<class T>
    static Status commit(const Lease& lease, const char* key, auto&& persist) {
        auto& state = Backend::storage(lease);
        return state.locked([&](Cache& cache) -> Status {
            const bool cached = cache.contains(key);
            if (cached && !cache.handle<Stored<T>>(key)) return fail("Resource type mismatch");
            auto saved = persist();
            if (!saved) return saved;
            ++state.revision;
            if (cached) return cache.remove(key);
            return {};
        });
    }

    template<class T>
    static Status write(const Lease& lease, const char* key, const T& value) {
        return commit<T>(lease, key, [&] { return Backend::template write<T>(lease, key, value); });
    }

    template<bool raw = false, class Store = Backend>
    static Status invalidate(const Lease& lease, const char* key) {
        auto& state = Store::storage(lease);
        return state.locked([&](Cache& cache) -> Status {
            if constexpr (Store::readThrough) {
                if (auto removed = Store::unload(cache, key, raw); !removed) return removed;
            } else if (cache.contains(key)) {
                if (auto removed = cache.unload(key); !removed) return removed;
            } else if (auto status = Store::invalidate(lease, key); !status) return status;
            if (!++state.revision) ++state.revision;
            return {};
        });
    }

public:
    RuntimeResources() = default;
#if ALPHA_PACKED_GAME
    RuntimeResources(Scene& cache, GameJobs& jobs) : backend_(cache, jobs) {}
#else
    explicit RuntimeResources(detail::World& world) : backend_(world) {}
#endif
    [[nodiscard]] auto memory() const noexcept { return backend_.memory(); }
#if ALPHA_PACKED_GAME && (!ALPHA_PS1 || (ALPHA_SCENE_WORLD && ALPHA_SCENE_MESH_LOD))
    // Called by the scene's drawing pass on the game thread. No disk reads
    // and no callback into the resource cache while the lock is held.
    [[nodiscard]] bool requestDetail(const auto& path) const {
        Scene::Guard guard(backend_.binding);
        if (!guard) return false;
        return guard.state->locked([&](Cache& cache) {
            using Link = detail::DetailRequests;
            if (!cache.contains(Link::name)) return true;
            auto h = cache.template handle<Link>(Link::name);
            if (!h) return false;
            auto* link = cache.get(*h);
            if constexpr (requires { path.c_str(); }) return link->request(link->context, path.c_str());
            else return link->request(link->context, path);
        });
    }
#endif
    [[nodiscard]] Version revision() const noexcept {
        Scene::Guard guard(backend_.binding);
        if (!guard) return 0;
        return guard.state->locked([&](Cache&) { return backend_.revision(*guard.state); });
    }

#if __has_include(<string>)
    [[nodiscard]] Result<Resource> readResource(const std::string& path) const {
        return access(path, readBytes);
    }
    [[nodiscard]] auto loadResource(std::string path) const {
        return schedule(std::move(path), readBytes);
    }
    [[nodiscard]] Status invalidateResource(const std::string& path) const {
        return access(path, invalidate<true>);
    }
#endif

    template<class T> [[nodiscard]] auto load(const auto& path) const {
        return access(path, read<T, false>);
    }
    template<class T> [[nodiscard]] auto loadShared(const auto& path) const {
        return access(path, read<T, true>);
    }
    template<class T> [[nodiscard]] auto loadAsync(const auto& path) const {
        return schedule(path, read<T, false>);
    }
    template<class T> [[nodiscard]] auto loadSharedAsync(const auto& path) const {
        return schedule(path, read<T, true>);
    }

    template<class T> requires (Backend::readThrough || !Backend::template asset<T>)
    [[nodiscard]] Status save(const auto& path, const T& value) const {
        return access(path, [&](const Lease& lease, const char* key) { return write(lease, key, value); });
    }

    template<class T> requires ((Backend::readThrough || !Backend::template asset<T>) && !Backend::template graph<T>)
    [[nodiscard]] auto saveAsync(const auto& path, T value) const {
        return schedule(path, [data = static_cast<T&&>(value)](const Lease& lease, const char* key) {
            return write(lease, key, data);
        });
    }

    template<class T> requires ((Backend::readThrough || !Backend::template asset<T>) && Backend::template graph<T>)
    [[nodiscard]] auto saveAsync(const auto& path, const T& value) const {
#if ALPHA_PS1
        return GameJobs{}.submit([&] { return save(path, value); });
#else
        Scene::Guard guard(backend_.binding);
        if (!guard) return Backend::template unavailable<Status>();
        auto key = detail::resourcePath<Backend::readThrough>(path, [](const char* name) -> Result<std::string> {
            return std::string(name);
        });
        if (!key) return backend_.jobs->submit([error = key.error()]() -> Status { return fail(error); });
        // Snapshot borrowed pointers while the caller owns the graph. Keep the
        // full lease so the job checks and invalidates the same cache as save().
        auto data = Backend::encodeGraph(key->c_str(), value);
        return backend_.jobs->submit([lease = backend_.acquire(guard.state), name = std::move(*key),
                                       data = std::move(data)]() -> Status {
            if (!data) return fail(data.error());
            return commit<T>(lease, name.c_str(), [&] { return Backend::writeGraph(lease, name.c_str(), *data); });
        });
#endif
    }
    template<class T> [[nodiscard]] auto watch(const auto& path) const;
    [[nodiscard]] Status unload(const auto& path) const { return access(path, invalidate<>); }

    // Idempotent release of a scene-owned key, including optional resources that
    // never loaded. Never invalidate a global provider or open an archive here.
    [[nodiscard]] Status releaseCached(const auto& path) const {
        return access(path, [](const Lease& lease, const char* key) -> Status {
            auto& state = Backend::storage(lease);
            return state.locked([&](Cache& cache) -> Status {
                if (!cache.contains(key)) return {};
                if (auto status = cache.unload(key); !status) return status;
                if (!++state.revision) ++state.revision;
                return {};
            });
        });
    }

    template<class T, class... Args>
    [[nodiscard]] Result<GameHandle<Stored<T>>> emplace(const auto& path, Args&&... args) const {
        return access(path, [&](const Lease& lease, const char* key) {
            auto& state = Backend::storage(lease);
            return state.locked([&](Cache& cache) {
                auto insert = [&]<class Store = Backend>() -> Result<GameHandle<Stored<T>>> {
                    if constexpr (Store::readThrough && Store::template asset<T>) {
                        auto asset = Store::snapshot(state, T(static_cast<Args&&>(args)...));
                        if (!asset) return fail(asset.error());
                        return cache.add(key, *asset);
                    } else if constexpr (Store::readThrough && Store::template graph<T>) {
                        auto root = [&] {
                            if constexpr (sizeof...(Args) == 1 && (std::is_same_v<T, std::remove_cvref_t<Args>> && ...))
                                return Store::template copyGraph<T>(args...);
                            else return Store::template copyGraph<T>(T(static_cast<Args&&>(args)...));
                        }();
                        if (!root) return fail(root.error());
                        return cache.add(key, *root);
                    } else return cache.emplace<Stored<T>>(key, static_cast<Args&&>(args)...);
                };
                auto handle = insert();
                if (handle) ++state.revision;
                return handle;
            });
        });
    }

    template<class T> [[nodiscard]] Result<GameHandle<Stored<T>>> add(const auto& path, const T& value) const {
        return emplace<T>(path, value);
    }

    template<class T> [[nodiscard]] Result<GameHandle<Stored<T>>> handle(const auto& path) const {
        return access(path, [&](const Lease& lease, const char* key) {
            return Backend::storage(lease).locked([&](Cache& cache) { return cache.handle<Stored<T>>(key); });
        });
    }

    template<class T> [[nodiscard]] T* get(GameHandle<T> handle) const noexcept {
        Scene::Guard guard(backend_.binding);
        if (!guard) return nullptr;
        return guard.state->locked([&](Cache& cache) { return cache.get(handle); });
    }

    template<class T, class... Args>
    [[nodiscard]] Result<T*> load(GameAssets& pack, const auto& path, Args&&... args) const {
        return access(path, [&](const Lease& lease, const char* key) {
            return Backend::storage(lease).locked([&](Cache& cache) {
                return cache.load<T>(pack, key, static_cast<Args&&>(args)...);
            });
        });
    }
};

template<class T>
class ValueWatch {
    friend class RuntimeResources;
    using Pin = std::conditional_t<RuntimeResources::Backend::template asset<T>, Asset<T>,
                                   RuntimeResources::Backend::Pin<T>>;
    using Version = RuntimeResources::Version;
    RuntimeResources resources_;
    Pin current_;
    Version revision_;
#if ALPHA_PS1 && !__has_include(<string>)
    char path_[96]{};
    const char* error_ = "";
#else
    std::string path_, error_;
#endif
    ValueWatch(RuntimeResources resources, const char* name, const Pin& initial, Version revision)
        : resources_(resources), current_(initial), revision_(revision) {
#if ALPHA_PS1 && !__has_include(<string>)
        std::memcpy(path_, name, std::strlen(name) + 1);
#else
        path_ = name;
#endif
    }

public:
    const Pin& current() {
        const Version version = resources_.revision();
        if (version != revision_) {
            revision_ = version;
            auto next = resources_.loadShared<T>(path_);
            if (next) {
                current_ = *next;
#if ALPHA_PS1 && !__has_include(<string>)
                error_ = "";
#else
                error_.clear();
#endif
            } else error_ = next.error();
        }
        return current_;
    }

    detail::SharedKey error() const noexcept { return error_; }
};

template<class T>
auto RuntimeResources::watch(const auto& path) const {
    if constexpr (!Backend::readThrough && Backend::template asset<T>) {
        return detail::resourcePath<Backend::readThrough>(path, [&]<class Store = Backend>(const char* key) {
            return static_cast<const Store&>(backend_).template watchAsset<T>(key);
        });
    } else {
        return detail::resourcePath<Backend::readThrough>(path, [&](const char* key) -> Result<ValueWatch<T>> {
#if ALPHA_PS1 && !__has_include(<string>)
            if (std::strlen(key) >= sizeof(ValueWatch<T>::path_)) return fail("Watch path too long");
#endif
            const auto version = revision();
            auto value = loadShared<T>(key);
            if (!value) return fail(value.error());
            return ValueWatch<T>(*this, key, *value, version);
        });
    }
}

#if ALPHA_PACKED_GAME
}
#endif
}
