#pragma once

#include <Alpha/Contracts/Reflection.hpp>
#include <array>
#include <cstdint>
#include <cstddef>
#include <memory>
#include <string_view>
#include <type_traits>

namespace Alpha::Engine {

template<class T>
consteval std::string_view serviceName() {
    if constexpr (requires { T::serviceId; }) return T::serviceId;
#if ALPHA_HAS_STATIC_REFLECTION
    else return std::define_static_string(std::meta::display_string_of(^^T));
#else
    else static_assert(sizeof(T) == 0, "Provide a serviceId when reflection is disabled");
#endif
}

struct ServiceKey {
    std::string_view type;
    std::uint64_t id, signature;
    std::size_t size, alignment;
    constexpr bool operator==(const ServiceKey&) const = default;
};

namespace detail {
constexpr std::uint64_t serviceHash(std::string_view text, std::uint64_t hash = 14695981039346656037ull) {
    for (unsigned char c : text) hash = (hash ^ c) * 1099511628211ull;
    return (hash ^ 255u) * 1099511628211ull;
}

template<class T>
consteval std::uint64_t serviceSignature() {
#if ALPHA_HAS_STATIC_REFLECTION
    using namespace std::meta;
    auto hash = serviceHash(display_string_of(^^T));
    for (auto field : nonstatic_data_members_of(^^T, access_context::unchecked())) {
        if (has_identifier(field)) hash = serviceHash(identifier_of(field), hash);
        hash = serviceHash(display_string_of(type_of(field)), hash);
        hash = (hash ^ offset_of(field).total_bits()) * 1099511628211ull;
    }
#elif defined(_MSC_VER)
    auto hash = serviceHash(__FUNCSIG__);
#else
    auto hash = serviceHash(__PRETTY_FUNCTION__);
#endif
    if constexpr (requires { T::serviceVersion; }) hash ^= T::serviceVersion;
    return hash;
}
}

template<class T>
inline constexpr ServiceKey serviceKey{serviceName<T>(), detail::serviceHash(serviceName<T>()),
                                       detail::serviceSignature<T>(), sizeof(T), alignof(T)};

struct ServiceExport {
    ServiceKey key;
    const void* table;
    bool (*valid)(const void*, bool) noexcept;
};

template<auto&... Tables>
inline constexpr std::array<ServiceExport, sizeof...(Tables)> exportServices{{
    {serviceKey<std::remove_cvref_t<decltype(Tables)>>, &Tables,
     [](const void* data, bool stateful) noexcept {
         using T = std::remove_cvref_t<decltype(Tables)>;
         if constexpr (requires(const T& t) { t.validService(stateful); })
             return static_cast<const T*>(data)->validService(stateful);
         else return true;
     }}...
}};

struct ServiceReader {
    void* context{};
    std::shared_ptr<const void> (*lookup)(void*, std::string_view, const ServiceKey&) noexcept{};

    template<class T>
    [[nodiscard]] std::shared_ptr<const T> get(std::string_view module) const noexcept {
        if (!lookup) return {};
        return std::static_pointer_cast<const T>(lookup(context, module, serviceKey<T>));
    }
};

}
