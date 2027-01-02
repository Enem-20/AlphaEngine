#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Contracts/Reflection.hpp>
#include <Alpha/Contracts/ResourceHandle.hpp>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>
#if __has_include(<span>)
#include <span>
#endif
#include <Alpha/Contracts/ModelVertex.hpp>
#if !ALPHA_PS1
#if !ALPHA_MEGADRIVE
#include <Alpha/Contracts/TextureLevels.hpp>
#endif
#include <algorithm>
#include <array>
#include <concepts>
#include <memory>
#include <string>
#include <string_view>

class ResourceMemory;
#endif

namespace Alpha::Engine {

namespace detail { class PackedResources; }

namespace detail {
#if __has_include(<span>)
template<class T> using AssetSpan = std::span<const T>;
#else
template<class T>
struct AssetSpan {
    const T* pointer{};
    std::size_t count{};
    constexpr const T* data() const noexcept { return pointer; }
    constexpr std::size_t size() const noexcept { return count; }
    constexpr std::size_t size_bytes() const noexcept { return count * sizeof(T); }
    constexpr bool empty() const noexcept { return !count; }
    constexpr const T& operator[](std::size_t i) const noexcept { return pointer[i]; }
    constexpr const T& front() const noexcept { return pointer[0]; }
    constexpr const T& back() const noexcept { return pointer[count - 1]; }
    constexpr const T* begin() const noexcept { return pointer; }
    constexpr const T* end() const noexcept { return count ? pointer + count : pointer; }
};
#endif
}

#if !ALPHA_PS1 && !ALPHA_MEGADRIVE
// Immutable, tightly packed levels in descending order. The owning asset
// also exposes RGBA pixels at level zero for the CPU and legacy renderers.
struct TextureMipData {
    TextureEncoding encoding{};
    detail::AssetSpan<std::uint8_t> bytes{};
    std::uint32_t levels{};
};
#endif

struct Texture {
    static constexpr auto assetType = "Texture";
    std::uint32_t width{}, height{};
    detail::AssetSpan<std::uint8_t> pixels;
#if !ALPHA_PS1 && !ALPHA_MEGADRIVE
    const TextureMipData* mips{};
#endif
};

struct Model {
    static constexpr auto assetType = "Model";
    detail::AssetSpan<ModelVertex> vertices;
    detail::AssetSpan<std::uint32_t> indices;
};

#if !ALPHA_PS1
struct AudioClip {
    static constexpr auto assetType = "AudioClip";
    std::uint32_t sampleRate{}, channels{};
    std::span<const float> samples;
    std::size_t frames() const noexcept { return channels ? samples.size() / channels : 0; }
};

struct AssetDecodeContext {
    const ResourceMemory* memory{};
    bool retryable{};

    [[nodiscard]] auto transient(std::string message) {
        retryable = true;
        return fail(std::move(message));
    }
};

struct AssetSchema;
namespace detail {
template<class T, bool metadata = false> const AssetSchema* describeAsset() noexcept;
}

struct DecodedAsset {
    const void* data{};
    void* owner{};
    void (*destroy)(void*) noexcept = nullptr;
    AssetDecodeContext context{};
    const AssetSchema* schema{};
};

struct AssetLoader {
    const char* extension;
    const char* type;
    std::size_t size, alignment;
    bool (*decode)(const std::byte*, std::size_t, DecodedAsset*, char*, std::size_t) noexcept;
};

namespace detail {
template<class Storage, class T>
concept AssetStorage = std::convertible_to<Storage*, const T*> ||
    requires(const Storage& storage) { { storage.asset } -> std::same_as<const T&>; };

template<AssetType T, class Storage> requires AssetStorage<Storage, T>
const T* assetData(Storage* storage) noexcept {
    if constexpr (std::convertible_to<Storage*, const T*>) return storage;
    else return std::addressof(storage->asset);
}

inline bool assetError(char* out, std::size_t capacity, std::string_view error) noexcept {
    if (out && capacity) {
        const auto n = std::min(capacity - 1, error.size());
        if (n) std::memcpy(out, error.data(), n);
        out[n] = 0;
    }
    return false;
}

template<auto Decode>
auto decodeAsset(std::span<const std::byte> bytes, AssetDecodeContext& context) {
    if constexpr (std::invocable<decltype(Decode), decltype(bytes), AssetDecodeContext&>)
        return Decode(std::move(bytes), context);
    else return Decode(std::move(bytes));
}
}

template<AssetType T, auto Decode>
constexpr AssetLoader assetLoader(const char* extension) {
    return {extension, T::assetType, sizeof(T), alignof(T),
        [](const std::byte* bytes, std::size_t size, DecodedAsset* out,
           char* error, std::size_t capacity) noexcept {
            auto decoded = detail::decodeAsset<Decode>({bytes, size}, out->context);
            if (!decoded) return detail::assetError(error, capacity, decoded.error());
            if (!*decoded) return detail::assetError(error, capacity, "Null decoded asset");
            using Storage = typename decltype(decoded)::value_type::element_type;
            static_assert(std::is_same_v<typename decltype(decoded)::value_type, std::unique_ptr<Storage>>);
            auto* owner = decoded->release();
            *out = {detail::assetData<T>(owner), owner,
                    [](void* p) noexcept { delete static_cast<Storage*>(p); }};
#if ALPHA_HAS_STATIC_REFLECTION && !defined(ALPHA_DISABLE_ASSET_BINDINGS)
#  if defined(ALPHA_NATIVE_METADATA)
            out->schema = detail::describeAsset<T, true>();
#  else
            out->schema = detail::describeAsset<T>();
#  endif
#endif
            return true;
        }};
}

template<auto Decode, std::size_t... N>
consteval auto assetDecoder(const char (&...extensions)[N]) {
    using Decoded = decltype(detail::decodeAsset<Decode>({}, std::declval<AssetDecodeContext&>()));
    using Storage = typename Decoded::value_type::element_type;
    if constexpr (AssetType<Storage>)
        return std::array{assetLoader<Storage, Decode>(extensions)...};
    else
        return std::array{assetLoader<decltype(Storage::asset), Decode>(extensions)...};
}

template<std::size_t... N>
consteval auto assetDecoders(const std::array<AssetLoader, N>&... groups) {
    std::array<AssetLoader, (N + ...)> table{};
    auto out = table.begin();
    ((out = std::copy(groups.begin(), groups.end(), out)), ...);
    return table;
}

#endif
struct AssetView {
    const char* type{};
    std::size_t size{}, alignment{};
    const void* data{};
#if ALPHA_PS1
    unsigned long long version{};
#else
    std::uint64_t version{};
#endif
    void* token{};
    void (*retain)(void*) noexcept = nullptr;
    void (*release)(void*) noexcept = nullptr;

    template<class T> const T* get() const noexcept {
        if (size != sizeof(T) || alignment != alignof(T) || !type ||
            std::strcmp(type, T::assetType) != 0) return nullptr;
        return static_cast<const T*>(data);
    }
};

template<class T>
class Asset {
public:
    Asset() = default;
    Asset(const Asset& other) noexcept : view_(other.view_) {
        if (view_.retain) view_.retain(view_.token);
    }
    Asset(Asset&& other) noexcept : view_(other.view_) { other.view_ = {}; }
    Asset& operator=(Asset other) noexcept {
        auto old = view_;
        view_ = other.view_;
        other.view_ = old;
        return *this;
    }
    ~Asset() { if (view_.release) view_.release(view_.token); }

    explicit operator bool() const noexcept { return view_.data != nullptr; }
    const T* get() const noexcept { return static_cast<const T*>(view_.data); }
    const T* operator->() const noexcept { return get(); }
    const T& operator*() const noexcept { return *get(); }
    [[nodiscard]] ResourceHandle<T> handle() const noexcept { return ResourceHandle<T>{view_.version}; }
    auto version() const noexcept { return view_.version; }

    [[nodiscard]] static Result<Asset> take(AssetView view) {
        if (!view.version) {
            if (view.release) view.release(view.token);
            return fail("Missing asset revision");
        }
        if (view.get<T>()) return Asset(view);
#if ALPHA_PS1
        if (view.release) view.release(view.token);
        return fail("Unexpected asset type");
#else
        std::string reason = std::string("Expected asset type ") + T::assetType +
                             ", got " + (view.type ? view.type : "unknown");
        if (view.release) view.release(view.token);
        return fail(std::move(reason));
#endif
    }
private:
    friend class detail::PackedResources;
    explicit Asset(AssetView view) noexcept : view_(view) {}
    AssetView view_{};
};

#if !ALPHA_PS1
using LoadAsset = bool (*)(void*, const char* path, const char* expectedType,
                           AssetView*, char*, std::size_t) noexcept;
using AssetEpoch = std::uint64_t (*)(void*) noexcept;

namespace detail { class NativeResources; }
template<class T> class AssetWatch;

class AssetReader {
public:
    AssetReader(void* context, LoadAsset read, AssetEpoch epoch) noexcept
        : context_(context), read_(read), epoch_(epoch) {}
    std::uint64_t revision() const noexcept { return epoch_ ? epoch_(context_) : 0; }
    template<class T> [[nodiscard]] Result<Asset<T>> load(const std::string& path) const {
        if (!read_) return fail("Asset service unavailable");
        if (path.find('\0') != path.npos) return fail("Invalid asset path");
        AssetView view;
        char error[512]{};
        if (!read_(context_, path.c_str(), T::assetType, &view, error, sizeof(error))) return fail(error);
        return Asset<T>::take(view);
    }
    template<class T> [[nodiscard]] Result<AssetWatch<T>> watch(std::string path) const;
private:
    template<class> friend class AssetWatch;
    void* context_;
    LoadAsset read_;
    AssetEpoch epoch_;
};

template<class T>
class AssetWatch {
public:
    [[nodiscard]] const Asset<T>& current() {
        const auto epoch = reader_.epoch_(reader_.context_);
        if (epoch != epoch_) {
            epoch_ = epoch;
            auto next = reader_.load<T>(path_);
            if (next) {
                current_ = std::move(*next);
                error_.clear();
            } else error_ = std::move(next).error();
        }
        return current_;
    }
    [[nodiscard]] std::string_view error() const noexcept { return error_; }

private:
    friend class AssetReader;
    friend class detail::NativeResources;
    std::shared_ptr<void> owner_;
    AssetWatch(AssetReader reader, std::string path, Asset<T> initial, std::uint64_t epoch)
        : reader_(reader), path_(std::move(path)), current_(std::move(initial)), epoch_(epoch) {}
    AssetReader reader_;
    std::string path_;
    Asset<T> current_;
    std::uint64_t epoch_;
    std::string error_;
};

template<class T>
Result<AssetWatch<T>> AssetReader::watch(std::string path) const {
    if (!epoch_) return fail("Asset watch unavailable");
    const auto epoch = epoch_(context_);
    auto initial = load<T>(path);
    if (!initial) return std::unexpected(std::move(initial).error());
    return AssetWatch<T>(*this, std::move(path), std::move(*initial), epoch);
}
#endif

}

