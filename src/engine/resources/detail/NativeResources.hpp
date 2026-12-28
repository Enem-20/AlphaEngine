#pragma once

#include <Alpha/Engine/Asset.hpp>
#include <Alpha/Engine/GameResources.hpp>
#include <Alpha/Engine/Jobs.hpp>
#include <Alpha/Engine/SaveFile.hpp>
#include <ResourceMemory.hpp>
#include <optional>

namespace Alpha::Engine::detail {

struct Reader;

class ALPHA_API NativeResources {
    World* world_{};
    ResourceMemory memory_;
public:
    struct Lease {
        SceneResources::Storage state;
        std::shared_ptr<Reader> reader;
    };
    static constexpr bool readThrough = false;
    template<class T> using Pin = std::shared_ptr<T>;
    template<class T> static constexpr bool asset = AssetType<T>;
    template<class T> static constexpr bool graph = binary::shape<T>() != binary::Shape::value;
    SceneResources::Binding binding;
    Jobs* jobs{};

    NativeResources() = default;
    explicit NativeResources(World& world);
    Lease acquire(const SceneResources::Storage& state) const;
    static SceneResources::State& storage(const Lease& lease) { return *lease.state; }
    ResourceMemory memory() const noexcept { return memory_; }
    std::uint64_t revision(const SceneResources::State&) const noexcept;

    template<class T> static std::future<T> unavailable() {
        std::promise<T> promise;
        promise.set_value(fail("Resource service unavailable"));
        return promise.get_future();
    }

    template<class T> static Result<Pin<T>> pin(const Lease& lease, T&& value) {
        return allocator(*lease.reader).makeShared<T>(std::move(value));
    }

    template<class T> static Result<T> read(const Lease& lease, const char* path) {
        return loadValue<T, false>(*lease.reader, path);
    }

    template<class T, bool shared>
    static auto readGraph(const Lease& lease, const char* path) {
        return loadValue<T, shared || binary::shape<T>() == binary::Shape::borrowed>(*lease.reader, path);
    }

    static std::string archivePath(const Lease& lease);
    static Result<std::string> localRoot(const Lease& lease);
    template<class T> static Result<T*> readPacked(const Lease& lease, SceneCache& cache, const char* key) {
        GameAssets archive;
        if (!cache.contains(key)) {
            if (auto status = archive.open(archivePath(lease).c_str()); !status) return fail(status.error());
        }
        return cache.load<T>(archive, key);
    }

    template<class T> static Result<Asset<T>> readAsset(const Lease& lease, const char* path) {
        auto view = readView(*lease.reader, path, T::assetType);
        if (!view) return fail(view.error());
        return Asset<T>::take(*view);
    }

    template<class T> Result<AssetWatch<T>> watchAsset(const char* path) const {
        auto source = std::make_shared<NativeResources>(*this);
        auto watch = AssetReader(source.get(), observe, epoch).watch<T>(path);
        if (watch) watch->owner_ = std::move(source);
        return watch;
    }

    template<class T> static Status write(const Lease& lease, const char* path, const T& value) {
        return writeValue(*lease.reader, path, encodeValue<T>, std::addressof(value));
    }

    struct Snapshot {
        std::string bytes;
        bool document;
    };
    template<class T> static Result<Snapshot> encodeGraph(const char* key, const T& value) {
        return snapshot(key, encodeValue<T>, std::addressof(value));
    }
    static Status writeGraph(const Lease&, const char* key, const Snapshot&);

    static Result<std::uint64_t> readBytes(const Lease&, const char* path, std::string& bytes);
    static Status invalidate(const Lease&, const char* path);

private:
    static const ResourceMemory& allocator(const Reader&) noexcept;
    static bool observe(void*, const char*, const char*, AssetView*, char*, std::size_t) noexcept;
    static std::uint64_t epoch(void*) noexcept;
    static Result<AssetView> readView(const Reader&, const char*, const char*);
    using Decode = void (*)(void*, std::string_view, std::string_view);
    static Status readValue(const Reader&, const std::string&, Decode, void*);
    using Encode = Result<std::string> (*)(const void*, std::string_view);
    static Status writeValue(const Reader&, const std::string&, Encode, const void*);
    static Result<Snapshot> snapshot(const std::string&, Encode, const void*);

    template<class T, bool stable>
    static auto loadValue(const Reader& reader, const std::string& path)
        -> Result<std::conditional_t<stable, std::shared_ptr<T>, T>> {
        using Output = Result<std::conditional_t<stable, std::shared_ptr<T>, T>>;
        std::optional<Output> result;
        auto status = readValue(reader, path, [](void* output, std::string_view bytes,
                        [[maybe_unused]] std::string_view format) {
            auto& pending = *static_cast<std::optional<Output>*>(output);
            auto decode = [&](auto... suffix) -> Output {
                if constexpr (stable) return deserializeShared<T>(bytes, suffix...);
                else return deserialize<T>(bytes, suffix...);
            };
#if ALPHA_DOCUMENT_FORMATS
            pending.emplace(decode(format));
#else
            pending.emplace(decode());
#endif
        }, &result);
        if (!status) return std::unexpected(std::move(status).error());
        return std::move(*result);
    }
    template<class T> static Result<std::string> encodeValue(const void* input,
                                                    [[maybe_unused]] std::string_view format) {
#if ALPHA_DOCUMENT_FORMATS
        return serialize(*static_cast<const T*>(input), format);
#else
        return serialize(*static_cast<const T*>(input));
#endif
    }
};

}
