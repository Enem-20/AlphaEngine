#pragma once

#include <Alpha/Engine/Asset.hpp>
#include <Alpha/Engine/GameJobs.hpp>
#include <Alpha/Engine/FixedGraph.hpp>
#if ALPHA_PS1
#include <Alpha/Engine/detail/GameArenas.hpp>
#else
#include <atomic>
#endif
#include <Alpha/Engine/GameResources.hpp>
#include <Alpha/Engine/detail/PackedModel.hpp>
#if __has_include(<Alpha/Engine/GameMaterials.hpp>)
#include <Alpha/Engine/GameMaterials.hpp>
#endif
#include <Alpha/Engine/detail/PackedSlots.hpp>

namespace Alpha::Engine::detail {

#if ALPHA_PS1
inline Status readPackedValue(auto& stream, auto& decode) {
    const unsigned size = stream.size();
    if (size > GameLimits::resourceBytes) return fail("Packed value exceeds resource budget");
    struct Buffer {
        void* data;
        ~Buffer() { resourceArena().release(data); }
    } buffer{resourceArena().allocate(size ? size : 1)};
    if (!buffer.data) return fail("Insufficient memory for packed value");
    auto count = stream.read(buffer.data, size);
    if (!count) return fail(count.error());
    return decode(buffer.data, *count);
}

inline auto& sharedStorage() {
    using Pool = fixed_detail::FixedStore<GameLimits::resources, GameLimits::resourceBytes, 9>;
    alignas(Pool) static unsigned char bytes[sizeof(Pool)];
    static Pool* pool = ::new (bytes) Pool;
    return *pool;
}

inline auto sharedSlotName() noexcept {
    struct Name { char text[9]{}; } name;
    static unsigned sequence{};
    do {
        unsigned n = ++sequence;
        for (unsigned i = 0; i < 8; ++i, n >>= 4) name.text[i] = "0123456789ABCDEF"[n & 15];
    } while (sharedStorage().find(name.text) != ~0u);
    return name;
}

struct PackedOwner {
    unsigned references, index;
    static void drop(PackedOwner* owner) noexcept {
        if (owner && !--owner->references) sharedStorage().erase(owner->index);
    }
};

template<class T>
class PackedShared {
    template<class> friend class PackedShared;
    struct Record {
        PackedOwner owner;
        T value;
    };
    PackedOwner* owner_{};
    T* value_{};

    explicit PackedShared(Record& record) noexcept : owner_(&record.owner), value_(&record.value) {}

public:
    PackedShared() = default;
    template<class U> PackedShared(const PackedShared<U>& other, T* value) noexcept
        : owner_(other.owner_), value_(value) {
        if (owner_) ++owner_->references;
    }
    PackedShared(const PackedShared& other) noexcept : PackedShared(other, other.value_) {}
    PackedShared& operator=(const PackedShared& other) noexcept {
        if (other.owner_) ++other.owner_->references;
        PackedOwner::drop(owner_);
        owner_ = other.owner_;
        value_ = other.value_;
        return *this;
    }
    ~PackedShared() { PackedOwner::drop(owner_); }

    template<class... Args> static Result<PackedShared> make(Args&&... args) {
        auto& pool = sharedStorage();
        auto slot = pool.insert<Record>(sharedSlotName().text, PackedOwner{1u, 0u}, static_cast<Args&&>(args)...);
        if (!slot) return fail(slot.error());
        auto* record = pool.address<Record>(*slot);
        record->owner.index = *slot;
        return PackedShared(*record);
    }

    AssetView detach(unsigned version) noexcept {
        AssetView view{nullptr, sizeof(T), alignof(T), value_, version, owner_,
                [](void* p) noexcept { ++static_cast<PackedOwner*>(p)->references; },
                [](void* p) noexcept { PackedOwner::drop(static_cast<PackedOwner*>(p)); }};
        owner_ = nullptr;
        value_ = nullptr;
        return view;
    }

    explicit operator bool() const noexcept { return value_ != nullptr; }
    T* get() const noexcept { return value_; }
    T* operator->() const noexcept { return get(); }
    T& operator*() const noexcept { return *get(); }
};
#else
template<class T> using PackedShared = std::shared_ptr<T>;
#endif

class PackedGraphArena {
#if ALPHA_PS1
    struct Entry {
        Entry* previous;
        unsigned slot;
    };
    Entry* last_{};
#else
    struct Entry {
        void* cell;
        void (*pop)(Entry&) noexcept;
    };
    Entry last_{};
#endif
    template<class T> struct Cell { Entry link; T value{}; };
    unsigned count_{};

public:
    PackedGraphArena() = default;
    PackedGraphArena(const PackedGraphArena&) = delete;
    PackedGraphArena& operator=(const PackedGraphArena&) = delete;
    ~PackedGraphArena() { rewind(0); }
    unsigned used() const noexcept { return count_; }

    void rewind(unsigned mark) noexcept {
        while (count_ > mark) {
#if ALPHA_PS1
            auto* item = last_;
            last_ = item->previous;
            --count_;
            sharedStorage().erase(item->slot);
#else
            --count_;
            last_.pop(last_);
#endif
        }
    }

    template<class T> Result<T*> emplace() {
#if ALPHA_PS1
        auto& pool = sharedStorage();
        auto slot = pool.insert<Cell<T>>(sharedSlotName().text);
        if (!slot) return fail(slot.error());
        auto* cell = pool.address<Cell<T>>(*slot);
        cell->link.slot = *slot;
        cell->link.previous = last_;
        last_ = &cell->link;
#else
        auto* cell = new (std::nothrow) Cell<T>{last_};
        if (!cell) return fail("Insufficient graph memory");
        last_ = {cell, [](Entry& head) noexcept {
            auto* item = static_cast<Cell<T>*>(head.cell);
            head = item->link;
            delete item;
        }};
#endif
        ++count_;
        return &cell->value;
    }
};

class PackedResources {
    struct GraphStorage { PackedGraphArena arena; };
    using Graph = FixedGraph<GameLimits::dynamic ? 0 : GameLimits::resources, 0, GraphStorage&>;
public:
    using Lease = SceneResources::Storage;
    static constexpr bool readThrough = true;
    template<class T> using Pin = PackedShared<T>;
    template<class T> static constexpr bool asset = AssetType<T> || requires(T* t, const char* key) {
        hasPackedAsset(t, key);
        packedAsset(t, key);
    };

    template<class T> static constexpr bool graph = [] {
        if constexpr (asset<T> || requires(T& item, GameAssets& pack, const char* key) { item.load(pack, key); })
            return false;
        else return fixed_detail::hasPointers<T>();
    }();

    SceneResources::Binding binding{};
#if !ALPHA_PS1
    GameJobs* jobs{};
#endif

    PackedResources() = default;
    PackedResources(SceneResources& cache, [[maybe_unused]] GameJobs& scheduler) : binding(cache.bind()) {
#if !ALPHA_PS1
        jobs = &scheduler;
#endif
    }
    static Lease acquire(const SceneResources::Storage& state) noexcept { return state; }
    static SceneResources::State& storage(const Lease& lease) { return *lease; }
#if !ALPHA_PS1
    template<class T> static GameTask<T> unavailable() {
        return GameJobs{}.submit([]() -> T { return fail("Resource service unavailable"); });
    }
#endif
    struct Memory {
        SceneResources::Binding binding;
        struct Stats { std::size_t capacity{}, used{}, allocations{}; };
        Stats stats() const noexcept {
            SceneResources::Guard guard(binding);
            if (!guard) return {};
            return guard.state->locked([](const SceneCache& cache) {
                return Stats{GameLimits::dynamic ? ~std::size_t{} : cache.capacityBytes(),
                             cache.usedBytes(), cache.size()};
            });
        }
    };
    Memory memory() const noexcept { return {binding}; }

    static unsigned revision(const SceneResources::State& state) noexcept { return state.revision; }

    template<class T> static Result<Pin<T>> pin(const Lease&, T&& value) {
#if ALPHA_PS1
        return PackedShared<T>::make(static_cast<T&&>(value));
#else
        return std::make_shared<T>(std::move(value));
#endif
    }

    template<class T, class Storage, class... Args>
    static Result<Asset<T>> capture(SceneResources::State& state, auto project, Args&&... args) {

        if (!++state.assetVersion) ++state.assetVersion;
#if ALPHA_PS1
        auto pin = PackedShared<Storage>::make(static_cast<Args&&>(args)...);
        if (!pin) return fail(pin.error());
        auto* object = project(**pin);
        auto view = pin->detach(state.assetVersion);
        view.size = sizeof(T);
        view.alignment = alignof(T);
        view.data = object;
#else
        struct Snapshot {
            std::atomic<unsigned> references;
            Storage value;
        };
        auto* data = new (std::nothrow) Snapshot{1u, Storage(static_cast<Args&&>(args)...)};
        if (!data) return fail("Insufficient memory for asset");
        AssetView view{nullptr, sizeof(T), alignof(T), project(data->value), state.assetVersion, data,
            [](void* p) noexcept { static_cast<Snapshot*>(p)->references.fetch_add(1, std::memory_order_relaxed); },
            [](void* p) noexcept {
                auto* snapshot = static_cast<Snapshot*>(p);
                if (snapshot->references.fetch_sub(1, std::memory_order_acq_rel) == 1) delete snapshot;
            }};
#endif
        if constexpr (AssetType<T>) view.type = T::assetType;
        return Asset<T>(view);
    }

    template<class T> static Result<Asset<T>> snapshot(SceneResources::State& state, T&& value) {
        return capture<T, T>(state, [](T& stored) { return &stored; }, static_cast<T&&>(value));
    }

#if __has_include(<string>)
    static Result<std::uint64_t> readBytes(const Lease& lease, const char* key, std::string& bytes) {
        const auto version = lease->locked([&](SceneCache&) { return revision(*lease); });
        GameAssets pack;
        if (auto status = pack.open(); !status) return fail(status.error());
        auto stream = pack.stream(key);
        if (!stream) return fail(stream.error());
        if (!GameLimits::dynamic && stream->size() > GameLimits::resourceBytes)
            return fail("Packed resource exceeds resource budget");
        bytes.resize(stream->size());
        auto count = stream->read(bytes.data(), stream->size());
        if (!count) return fail(count.error());
        return version;
    }
#endif

    static Status unload(SceneCache& cache, const char* key, bool raw) {
        auto drop = [&](const char* path) -> Status {
            if (!raw || cache.contains(path)) return cache.unload(path);
            GameAssets pack;
            if (auto status = pack.open(); !status) return status;
            if (auto stream = pack.stream(key); !stream) return fail(stream.error());
            return {};
        };
#if __has_include(<Alpha/Engine/GameMaterials.hpp>)
        if (GameMaterials::isTexture(key))
            return GameMaterials::resolve(key, [&]<class>(const char* path) { return drop(path); });
#endif
        return drop(key);
    }

#if __has_include(<Alpha/Engine/GameMaterials.hpp>)
    template<class T>
    static Result<Asset<T>> fromPage(SceneResources::State& state, SceneCache& cache, const char* key) {
        Asset<T> asset;
        auto status = GameMaterials::resolve(key, [&]<class Page>(const char* path) -> Status {
            auto loaded = cache.load<Page>(path);
            if (!loaded) return fail(loaded.error());
            auto& page = **loaded;
            if constexpr (std::is_same_v<T, Texture>) {
                if (!page.image_) {
                    struct Image { Texture view; std::uint8_t rgba[Page::capacity * 4]; };
                    auto image = capture<Texture, Image>(state, [&](Image& storage) {
                        const auto source = page.texture();
                        const auto count = source.width * source.height;
                        if (source.rgba) std::memcpy(storage.rgba, source.rgba, count * 4);
                        else for (unsigned i = 0; i < count; ++i)
                            TexturePage::expand(source.pixels[i], storage.rgba + i * 4);
                        storage.view = {source.width, source.height, {storage.rgba, count * 4}};
                        return &storage.view;
                    });
                    if (!image) return fail(image.error());
                    page.image_ = *image;
                }
                asset = page.image_;
            } else {
                if (!page.description_) {
                    auto value = GameMaterials::describe<T>(path);
                    if (!value) return fail(value.error());
                    auto description = snapshot(state, static_cast<T&&>(*value));
                    if (!description) return fail(description.error());
                    page.description_ = *description;
                }
                asset = page.description_;
            }
            return {};
        });
        if (!status) return fail(status.error());
        return asset;
    }
#endif

    template<class T> static Result<T*> readPacked(const Lease&, SceneCache& cache, const char* key) {
        return cache.load<T>(key);
    }

    template<class T> static Result<Asset<T>> readAsset(const Lease& lease, const char* key) {
        return lease->locked([&](SceneCache& cache) -> Result<Asset<T>> {
#if __has_include(<Alpha/Engine/GameMaterials.hpp>)
            if constexpr (std::is_same_v<T, Texture> || std::is_same_v<T, Material>) {
                if (GameMaterials::isTexture(key)) return fromPage<T>(*lease, cache, key);
            }
#endif
            if (cache.contains(key)) {
                auto cached = cache.load<Asset<T>>(key);
                if (!cached) return fail(cached.error());
                return **cached;
            }
            auto asset = loadAsset<T>(lease, key);
            if (!asset) return fail(asset.error());
            auto added = cache.add(key, *asset);
            if (!added) return fail(added.error());
            return *asset;
        });
    }

private:
    template<class T>
#if !ALPHA_PS1
    [[gnu::cold]]
#endif
    static Result<Asset<T>> loadAsset(const Lease& lease, const char* key) {
        if constexpr (std::is_same_v<T, Model>) return loadPackedModel<PackedResources>(*lease, key);
        else {
            auto value = read<T>(lease, key);
            if (!value) return fail(value.error());
            return snapshot(*lease, static_cast<T&&>(*value));
        }
    }

public:
    template<class T> static Result<T> read(const Lease&, const char* key) {
        T value{};
        auto decode = [&](const void* data, unsigned size) {
            return loadFixed(data, size, value, GameLimits::dynamic ? ~0u : GameLimits::resourceBytes);
        };
        auto found = PackedSlots::readResource(key, decode);
        if (!found) return fail(found.error());
        if (!*found) {
            if constexpr (requires(T* t) { hasPackedAsset(t, key); packedAsset(t, key); }) {
                if (hasPackedAsset(static_cast<T*>(nullptr), key))
                    return packedAsset(static_cast<T*>(nullptr), key);
            }
            if (auto status = readPack(key, decode); !status) return fail(status.error());
        }
        return value;
    }

    template<class T, bool> static Result<Pin<T>> readGraph(const Lease& lease, const char* key) {
        return lease->locked([&](SceneCache& cache) -> Result<Pin<T>> {
            if (cache.contains(key)) {
                auto entry = cache.load<Pin<T>>(key);
                if (!entry) return fail(entry.error());
                return **entry;
            }
            Pin<T> root;
            auto decode = [&](const void* bytes, unsigned size) -> Status {
                auto loaded = decodeGraph<T>(bytes, size);
                if (!loaded) return fail(loaded.error());
                root = *loaded;
                return {};
            };
            auto found = PackedSlots::readResource(key, decode);
            if (!found) return fail(found.error());
            if (!*found) {
                if (auto status = readPack(key, decode); !status) return fail(status.error());
            }
            if (auto handle = cache.add(key, root); !handle) return fail(handle.error());
            return root;
        });
    }

    template<class T> static Result<Pin<T>> copyGraph(const T& value) {
        unsigned char bytes[GameSlot::capacity];
        auto size = encodeGraph(bytes, sizeof(bytes), value);
        if (!size) return fail(size.error());
        return decodeGraph<T>(bytes, *size);
    }

#if !ALPHA_PS1
    template<class T> static Result<std::string> encodeGraph(const char*, const T& value) {
        std::string bytes(GameSlot::capacity, '\0');
        auto size = encodeGraph(bytes.data(), bytes.size(), value);
        if (!size) return fail(size.error());
        bytes.resize(*size);
        return bytes;
    }

    static Status writeGraph(const Lease&, const char* key, const std::string& bytes) {
        return PackedSlots::writeResource(key, [&](void* data, unsigned capacity) -> Result<unsigned> {
            if (bytes.size() > capacity) return fail("Graph exceeds save slot capacity");
            std::memcpy(data, bytes.data(), bytes.size());
            return static_cast<unsigned>(bytes.size());
        });
    }
#endif

    template<class T> static Status write(const Lease&, const char* key, const T& value) {
        return PackedSlots::writeResource(key, [&](void* data, unsigned capacity) {
            if constexpr (graph<T>) return encodeGraph(data, capacity, value);
            else return saveFixed(data, capacity, value);
        });
    }

private:
    template<class T> static Result<unsigned> encodeGraph(void* data, unsigned capacity, const T& value) {
        GraphStorage storage;
        return Graph(storage).save(data, capacity, value);
    }

    template<class T> static Result<Pin<T>> decodeGraph(const void* bytes, unsigned size) {
#if ALPHA_PS1
        auto allocated = Pin<GraphStorage>::make();
        if (!allocated) return fail(allocated.error());
        auto& owner = *allocated;
#else
        auto owner = std::make_shared<GraphStorage>();
#endif
        Graph reader(*owner);
        auto root = reader.restore<T>(bytes, size, GameLimits::dynamic ? ~0u : GameLimits::resourceBytes);
        if (!root) return fail(root.error());
        return Pin<T>(owner, *root);
    }

    static Status readPack(const char* key, auto& decode) {
        GameAssets pack;
        if (auto status = pack.open(); !status) return status;
        auto stream = pack.stream(key);
        if (!stream) return fail(stream.error());
#if ALPHA_PS1
        return readPackedValue(*stream, decode);
#else
        const unsigned size = stream->size();
        std::unique_ptr<unsigned char[]> buffer(new (std::nothrow) unsigned char[size]);
        if (!buffer) return fail("Insufficient memory for packed value");
        auto* bytes = buffer.get();
        auto count = stream->read(bytes, size);
        if (!count) return fail(count.error());
        return decode(bytes, *count);
#endif
    }
};

}
