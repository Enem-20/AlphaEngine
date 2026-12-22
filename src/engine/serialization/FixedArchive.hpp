#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Engine/detail/RecordReflection.hpp>
#if !ALPHA_PS1
#include <bit>
#endif
#include <cstdint>
#include <cstring>
#include <type_traits>
#if __has_include(<optional>)
#include <optional>
#endif
#if __has_include(<array>)
#include <array>
#endif
#if __has_include(<vector>) && __has_include(<string>)
#include <string>
#include <vector>
#endif

namespace Alpha::Engine {
namespace fixed_detail {

using Byte = unsigned char;

template<class To, class From> constexpr To bitsOf(const From& value) noexcept {
#if ALPHA_PS1
    return __builtin_bit_cast(To, value);
#else
    return std::bit_cast<To>(value);
#endif
}

constexpr unsigned mix(unsigned hash, unsigned value) noexcept {
    return (hash ^ value) * 16777619u;
}

constexpr unsigned hash(const char* text) noexcept {
    unsigned result = 2166136261u;
    while (*text) result = mix(result, static_cast<Byte>(*text++));
    return result;
}

template<class T> consteval unsigned name() {
    if constexpr (requires { &T::type; }) {
        if constexpr (!std::is_member_pointer_v<decltype(&T::type)>)
            if constexpr (requires { typename std::integral_constant<unsigned, hash(T::type)>; })
                return hash(T::type);
    }
#ifdef _MSC_VER
    return hash(__FUNCSIG__);
#else
    const char* type = __PRETTY_FUNCTION__;
    while (*type && !(type[0] == 'T' && type[1] == ' ' && type[2] == '=' && type[3] == ' ')) ++type;
    if (!*type) return hash(__PRETTY_FUNCTION__);
    type += 4;
    unsigned result = 2166136261u;
    while (*type && *type != ';' && *type != ']') result = mix(result, static_cast<Byte>(*type++));
    return result;
#endif
}

struct Unsupported {};

#if ALPHA_HAS_STATIC_REFLECTION
template<class T> consteval bool canVisit() {
    for (auto field : binary::storedMembers<T>()) {
        if (!std::meta::has_identifier(field) || std::meta::is_bit_field(field)) return false;
        auto type = std::meta::type_of(field);
        if (std::meta::is_reference_type(type) || std::meta::is_volatile_type(type) ||
            std::meta::is_const_type(type)) return false;
    }
    return true;
}
#endif

template<class T, class F> constexpr auto fields(T& value, F visit) {
    using U = std::remove_cv_t<T>;
    if constexpr (requires { U::fields(value, visit); }) return U::fields(value, visit);
#if ALPHA_HAS_STATIC_REFLECTION
    else if constexpr (binary::userRecord<U>()) {
        if constexpr (!std::meta::bases_of(^^U, std::meta::access_context::unchecked()).empty())
            return Unsupported{};
        else if constexpr (!canVisit<U>()) return Unsupported{};
        else {
            static constexpr auto members = binary::storedMembers<U>();
            return [&]<std::size_t... I>(std::index_sequence<I...>) {
                return visit(value.[:members[I]:]...);
            }(std::make_index_sequence<members.size()>{});
        }
    }
#endif
    else if constexpr (!std::is_aggregate_v<U> || std::is_union_v<U> || !std::is_standard_layout_v<U>)
        return Unsupported{};
    else if constexpr (std::is_empty_v<U>) return visit();
#if __cpp_structured_bindings >= 202411L
    else {
        auto& [...fields] = value;
        return visit(fields...);
    }
#else
    else if constexpr (!requires { U{{}}; }) return Unsupported{};
#include <Alpha/Engine/detail/FixedFields.inc>
    else return Unsupported{};
#endif
}

template<class T> struct Sequence {
    static constexpr unsigned tag = 0;
};
template<class T> inline constexpr bool optional = false;
#if __has_include(<optional>)
template<class T> inline constexpr bool optional<std::optional<T>> = true;
#endif
template<class T> inline constexpr std::size_t arrayExtent = ~std::size_t{};
#if __has_include(<array>)
template<class T, std::size_t N> inline constexpr std::size_t arrayExtent<std::array<T, N>> = N;
#endif
#if __has_include(<vector>) && __has_include(<string>)
template<class T, class A> struct Sequence<std::vector<T, A>> {
    static constexpr unsigned tag = 'v';
};
template<class C, class Traits, class A> struct Sequence<std::basic_string<C, Traits, A>> {
    static constexpr unsigned tag = 's';
};
#endif

template<class T> consteval unsigned schema();

template<class... F> struct Members {
    static consteval unsigned digest() {
        unsigned result = 2166136261u;
        ((result = mix(result, schema<std::remove_cv_t<F>>())), ...);
        return result;
    }
};

struct Describe {
    template<class... F> constexpr Members<F...> operator()(F&...) const { return {}; }
};

template<class T> using Layout = decltype(fields(std::declval<T&>(), Describe{}));

template<class T> consteval unsigned schema() {
    if constexpr (std::is_same_v<T, bool>) return 'b';
    else if constexpr (std::is_same_v<T, char>) return 'c';
    else if constexpr (std::is_integral_v<T>) return mix(std::is_signed_v<T> ? 'i' : 'u', sizeof(T));
    else if constexpr (std::is_floating_point_v<T>) return mix('f', sizeof(T));
    else if constexpr (std::is_enum_v<T>) return mix(name<T>(), schema<std::underlying_type_t<T>>());
    else if constexpr (optional<T>) return mix('?', schema<typename T::value_type>());
    else if constexpr (arrayExtent<T> != ~std::size_t{})
        return mix(mix('[', arrayExtent<T>), schema<typename T::value_type>());
    else if constexpr (Sequence<T>::tag) return mix(Sequence<T>::tag, schema<typename T::value_type>());
    else if constexpr (std::is_bounded_array_v<T>)
        return mix(mix('[', std::extent_v<T>), schema<std::remove_extent_t<T>>());
    else if constexpr (std::is_same_v<Layout<T>, Unsupported>) return 0;
    else return mix(name<T>(), Layout<T>::digest());
}

inline unsigned checksum(const Byte* data, unsigned size) noexcept {
    unsigned result = 2166136261u;
    for (unsigned i = 0; i < size; ++i) result = mix(result, data[i]);
    return result;
}

template<class U> inline U read(const Byte* data) noexcept {
    U value = 0;
#if !ALPHA_PS1
    if constexpr (std::endian::native == std::endian::little) {
        std::memcpy(&value, data, sizeof(U));
        return value;
    }
#endif
    for (unsigned i = 0; i < sizeof(U); ++i)
        value |= static_cast<U>(data[i]) << (8 * i);
    return value;
}

template<class U> inline void write(Byte* data, U value) noexcept {
#if !ALPHA_PS1
    if constexpr (std::endian::native == std::endian::little) {
        std::memcpy(data, &value, sizeof(U));
        return;
    }
#endif
    for (unsigned i = 0; i < sizeof(U); ++i)
        data[i] = static_cast<Byte>(value >> (8 * i));
}

}

template<class T> consteval unsigned fixedSchema() {
    return fixed_detail::schema<std::remove_cvref_t<T>>();
}

template<bool Reading>
class FixedArchive {
    using Byte = fixed_detail::Byte;
    using Data = std::conditional_t<Reading, const Byte, Byte>;
    using Buffer = std::conditional_t<Reading, const void, void>;
    static constexpr unsigned magic = 0x31534641;
    static_assert(sizeof(unsigned) == 4 && sizeof(Byte) == 1);

public:
    static constexpr bool reading = Reading;
    static constexpr unsigned headerSize = 16;

    FixedArchive(Buffer* buffer, unsigned size, unsigned schema, unsigned maxDynamicBytes = ~0u) noexcept
        : data_(static_cast<Data*>(buffer)), size_(size), schema_(schema), budget_(maxDynamicBytes) {
        if (!buffer || size < headerSize) return;
        if constexpr (reading) {
            if (fixed_detail::read<unsigned>(data_) != magic ||
                fixed_detail::read<unsigned>(data_ + 4) != schema ||
                fixed_detail::read<unsigned>(data_ + 8) != size - headerSize ||
                fixed_detail::read<unsigned>(data_ + 12) !=
                    fixed_detail::checksum(data_ + headerSize, size - headerSize)) return;
        }
        valid_ = true;
    }

    static FixedArchive measure(unsigned schema) noexcept requires (!reading) {
        FixedArchive counter(nullptr, ~0u, schema);
        counter.valid_ = true;
        return counter;
    }

    bool valid() const noexcept { return valid_; }
    unsigned remaining() const noexcept { return valid_ ? size_ - cursor_ : 0; }

    [[nodiscard]] Status writeBytes(const void* data, unsigned count) requires (!reading) {
        if (!valid_ || (count && !data) || count > remaining()) {
            valid_ = false;
            return fail("Invalid archive or insufficient storage");
        }
        if (data_ && count) std::memmove(data_ + cursor_, data, count);
        cursor_ += count;
        return {};
    }
    [[nodiscard]] Result<const Byte*> readBytes(unsigned count) requires reading {
        if (!valid_ || count > remaining()) {
            valid_ = false;
            return fail("Invalid or truncated archive");
        }
        const auto* bytes = data_ + cursor_;
        cursor_ += count;
        return bytes;
    }

    template<class... T> [[nodiscard]] Status write(const T&... values) requires (!reading) {
        return transferAll<true>(values...);
    }
    template<class... T> [[nodiscard]] Status read(T&... values) requires reading {
        return transferAll<true>(values...);
    }
    template<class... T> [[nodiscard]] Status verifyType() requires reading {
        valid_ = valid_ && (check<T>() && ...);
        if (!valid_) return fail("Unsupported field or invalid archive");
        return {};
    }
    template<class... T> [[nodiscard]] Status verify(T&...) requires reading {
        return verifyType<T...>();
    }
    template<class... T> [[nodiscard]] Status operator()(const T&... values) requires (!reading) {
        return write(values...);
    }
    template<class... T> [[nodiscard]] Status operator()(T&... values) requires reading {
        return read(values...);
    }

    [[nodiscard]] Result<unsigned> finish() requires (!reading) {
        if (!valid_) return fail("Invalid archive or insufficient storage");
        if (!data_) return cursor_;
        fixed_detail::write(data_, magic);
        fixed_detail::write(data_ + 4, schema_);
        fixed_detail::write(data_ + 8, cursor_ - headerSize);
        fixed_detail::write(data_ + 12, fixed_detail::checksum(data_ + headerSize, cursor_ - headerSize));
        return cursor_;
    }

    [[nodiscard]] Status finish() const requires reading {
        if (!valid_ || cursor_ != size_) return fail("Invalid archive or trailing data");
        return {};
    }

private:
    template<unsigned, unsigned, class> friend class FixedGraph;

    template<class... Members> bool checkMembers(fixed_detail::Members<Members...>) {
        return (check<Members>() && ...);
    }

    template<class T> bool length(unsigned& count) {
        using V = typename T::value_type;
        if (!transfer<true>(count) || count > remaining()) return false;
        if constexpr (requires { T::fixed_capacity; }) {
            if (count > T::fixed_capacity) return false;
        } else if constexpr (reading) {
            if (count > budget_ / sizeof(V)) return false;
            budget_ -= count * sizeof(V);
        }
        return true;
    }

    template<class T> bool check() {
        if constexpr (std::is_const_v<T> || std::is_volatile_v<T>) return false;
        else if constexpr (fixed_detail::optional<T>) {
            bool present{};
            return transfer<true>(present) && (!present || check<typename T::value_type>());
        } else if constexpr (fixed_detail::arrayExtent<T> != ~std::size_t{}) {
            for (unsigned i = 0; i < fixed_detail::arrayExtent<T>; ++i)
                if (!check<typename T::value_type>()) return false;
            return true;
        } else if constexpr (fixed_detail::Sequence<T>::tag) {
            unsigned count{};
            if (!length<T>(count)) return false;
            for (unsigned i = 0; i < count; ++i) {
                const auto start = cursor_;
                if (!check<typename T::value_type>() || cursor_ == start) return false;
            }
            return true;
        } else if constexpr (std::is_bounded_array_v<T>) {
            for (unsigned i = 0; i < std::extent_v<T>; ++i)
                if (!check<std::remove_extent_t<T>>()) return false;
            return true;
        } else if constexpr ((std::is_arithmetic_v<T> || std::is_enum_v<T>) && sizeof(T) <= 8) {
            T temp{};
            return transfer<false>(temp);
        } else if constexpr (std::is_same_v<fixed_detail::Layout<T>, fixed_detail::Unsupported>) return false;
        else return checkMembers(fixed_detail::Layout<T>{});
    }

    template<bool Apply, class... T> Status transferAll(T&... values) {
        valid_ = valid_ && (transfer<Apply>(values) && ...);
        if (!valid_) return fail("Unsupported field or invalid archive");
        return {};
    }

    template<bool Apply, class T, class Graph = void> bool transfer(T& value, Graph* graph = nullptr) {
        using U = std::remove_cv_t<T>;
        if constexpr ((reading && std::is_const_v<T>) || std::is_volatile_v<T>) return false;
        else if constexpr (std::is_pointer_v<U>) {
            using P = std::remove_pointer_t<U>;
            if constexpr (std::is_void_v<Graph> || !std::is_object_v<P> || std::is_volatile_v<P> ||
                          std::is_array_v<P> || !requires { sizeof(P); }) return false;
            else return graph->reference(*this, value);
        } else if constexpr (fixed_detail::optional<U>) {
            bool present = bool(value);
            if (!transfer<Apply>(present)) return false;
            if constexpr (reading) {
                if (present) value.emplace();
                else value.reset();
            }
            return !present || transfer<Apply>(*value, graph);
        } else if constexpr (fixed_detail::Sequence<U>::tag) {
            using V = typename U::value_type;
            unsigned count{};
            if constexpr (!reading) {
                if constexpr (requires { value.valid(); }) if (!value.valid()) return false;
                if (value.size() > ~0u) return false;
                count = static_cast<unsigned>(value.size());
            }
            if (!length<U>(count)) return false;
            if constexpr (reading) {
                if (count > value.max_size()) return false;
                value.resize(count);
                if (value.size() != count) return false;
            }
            for (unsigned i = 0; i < count; ++i) {
                const auto start = cursor_;
                if constexpr (std::is_same_v<V, bool>) {
                    bool bit = value[i];
                    if (!transfer<Apply>(bit)) return false;
                    if constexpr (reading) value[i] = bit;
                } else if (!transfer<Apply>(value[i], graph)) return false;
                if (cursor_ == start) return false;
            }
            if constexpr (reading && requires { value.valid(); }) return value.valid();
            return true;
        } else if constexpr (std::is_bounded_array_v<U> || fixed_detail::arrayExtent<U> != ~std::size_t{}) {
            for (auto& field : value) if (!transfer<Apply>(field, graph)) return false;
            return true;
        } else if constexpr ((std::is_arithmetic_v<U> || std::is_enum_v<U>) && sizeof(U) <= 8) {
            if (sizeof(U) > remaining()) return false;
            using Bits = std::conditional_t<sizeof(U) == 1, std::uint8_t,
                         std::conditional_t<sizeof(U) == 2, std::uint16_t,
                         std::conditional_t<sizeof(U) == 4, std::uint32_t, unsigned long long>>>;
            if constexpr (reading) {
                const Bits bits = fixed_detail::read<Bits>(data_ + cursor_);
                if constexpr (std::is_same_v<U, bool>) {
                    if (bits > 1) return false;
                }
                if constexpr (Apply) value = fixed_detail::bitsOf<U>(bits);
            } else if (data_) fixed_detail::write(data_ + cursor_, fixed_detail::bitsOf<Bits>(value));
            cursor_ += sizeof(U);
            return true;
        } else {
            auto result = fixed_detail::fields(value, [&](auto&... member) {
                return (this->template transfer<Apply>(member, graph) && ...);
            });
            if constexpr (std::is_same_v<decltype(result), bool>) return result;
            else return false;
        }
    }

    Data* data_;
    unsigned size_, schema_, budget_, cursor_ = headerSize;
    bool valid_{};
};

using FixedWriter = FixedArchive<false>;
using FixedReader = FixedArchive<true>;

template<class T> [[nodiscard]] Result<unsigned> saveFixed(void* buffer, unsigned capacity, const T& value) {
    FixedWriter writer{buffer, capacity, fixedSchema<T>()};
    if (!writer.write(value)) return fail("Cannot encode fixed archive");
    return writer.finish();
}

template<class T> [[nodiscard]] Status loadFixed(const void* buffer, unsigned size, T& value, unsigned maxDynamicBytes = ~0u) {
    FixedReader reader{buffer, size, fixedSchema<T>(), maxDynamicBytes};
    auto check = reader;
    if (!check.verify(value) || !check.finish()) return fail("Cannot decode fixed archive");
    return reader.read(value);
}

}
