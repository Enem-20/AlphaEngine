#pragma once
#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Engine/detail/FixedBytes.hpp>
#include <Alpha/Engine/detail/FixedSchema.hpp>
#if !ALPHA_PS1
#include <bit>
#endif
#include <cstring>

namespace Alpha::Engine {
namespace fixed_detail {
template<class To, class From> constexpr To bitsOf(const From& value) noexcept {
#if ALPHA_PS1
    return __builtin_bit_cast(To, value);
#else
    return std::bit_cast<To>(value);
#endif
}

inline unsigned checksum(const Byte* data, unsigned size) noexcept {
    unsigned result = 2166136261u;
    for (unsigned i = 0; i < size; ++i) result = mix(result, data[i]);
    return result;
}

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

    // A record inside an already checked archive has no independent header.
    // Still enforce the record boundary and dynamic allocation budget.
    static FixedArchive nested(const void* data, unsigned size, unsigned maxDynamicBytes) noexcept requires reading {
        FixedArchive record(nullptr, size, 0, maxDynamicBytes);
        record.data_ = static_cast<const Byte*>(data);
        record.cursor_ = 0;
        record.valid_ = data != nullptr;
        return record;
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

    // For callers that supply their own record-level diagnostic. Identical
    // validation and sticky failure to read/write without a temporary Status.
    template<class... T> [[nodiscard]] bool tryWrite(const T&... values) requires (!reading) {
        return transferAll(values...);
    }
    template<class... T> [[nodiscard]] bool tryRead(T&... values) requires reading {
        return transferAll(values...);
    }
    template<class... T> [[nodiscard]] Status write(const T&... values) requires (!reading) {
        if (!tryWrite(values...)) return fail("Unsupported field or invalid archive");
        return {};
    }
    template<class... T> [[nodiscard]] Status read(T&... values) requires reading {
        if (!tryRead(values...)) return fail("Unsupported field or invalid archive");
        return {};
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

    template<class... T> bool transferAll(T&... values) {
        valid_ = valid_ && (transfer<true>(values) && ...);
        return valid_;
    }

    // Public entry points check validity before descending into fields.
    // Each field only needs to check its own remaining byte range.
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
            if (sizeof(U) > size_ - cursor_) return false;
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
        } else if constexpr (fixed_detail::nativeWords && fixed_detail::wordRecord<U>()) {
            if (sizeof(U) > size_ - cursor_) return false;
            if constexpr (reading) {
                if constexpr (Apply) fixed_detail::copyBytes(std::addressof(value), data_ + cursor_, sizeof(U));
            } else if (data_) fixed_detail::copyBytes(data_ + cursor_, std::addressof(value), sizeof(U));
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
