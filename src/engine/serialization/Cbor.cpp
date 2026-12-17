#include "Cbor.hpp"
#include <Alpha/Json/Utf8.hpp>
#include <Alpha/Engine/Serialization.hpp>
#include <bit>
#include <cmath>
#include <cstring>
#if !defined(ALPHA_DISABLE_SIMD) && (defined(__SSE2__) || defined(_M_X64))
#include <immintrin.h>
#endif
#if defined(__STDCPP_FLOAT16_T__) && __has_include(<stdfloat>)
#include <stdfloat>
#endif

namespace Alpha::Engine::detail {
namespace {

std::size_t asciiEnd(std::string_view text, std::size_t i) noexcept {
#if !defined(ALPHA_DISABLE_SIMD) && (defined(__SSE2__) || defined(_M_X64))
    while (text.size() - i >= 16) {
        const auto block = _mm_loadu_si128(reinterpret_cast<const __m128i*>(text.data() + i));
        const auto mask = static_cast<unsigned>(_mm_movemask_epi8(block));
        if (mask) return i + static_cast<unsigned>(std::countr_zero(mask));
        i += 16;
    }
#endif
    while (text.size() - i >= 8) {
        std::uint64_t word;
        std::memcpy(&word, text.data() + i, sizeof(word));
        const auto mask = word & 0x8080808080808080ull;
        if (mask) {
            const auto bits = std::endian::native == std::endian::little
                ? std::countr_zero(mask) : std::countl_zero(mask);
            return i + static_cast<unsigned>(bits) / 8;
        }
        i += 8;
    }
    while (i < text.size() && static_cast<unsigned char>(text[i]) < 0x80) ++i;
    return i;
}

#if !defined(ALPHA_DISABLE_SIMD) && defined(__SSE2__) && (defined(__GNUC__) || defined(__clang__)) && !defined(_MSC_VER)
__attribute__((target("avx2")))
std::size_t asciiEndAvx2(std::string_view text, std::size_t i) noexcept {
    while (text.size() - i >= 32) {
        const auto block = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(text.data() + i));
        const auto mask = static_cast<unsigned>(_mm256_movemask_epi8(block));
        if (mask) return i + static_cast<unsigned>(std::countr_zero(mask));
        i += 32;
    }
    return asciiEnd(text, i);
}
#endif

Status validateText(std::string_view text) {
    for (std::size_t i = 0; i < text.size();) {
        if (static_cast<unsigned char>(text[i]) >= 0x80) {
            if (!Json::consumeUtf8(text, i)) return fail("Invalid CBOR UTF-8");
            continue;
        }
        if (i + 1 == text.size() || static_cast<unsigned char>(text[i + 1]) >= 0x80) {
            ++i;
            continue;
        }
#if !defined(ALPHA_DISABLE_SIMD) && defined(__SSE2__) && (defined(__GNUC__) || defined(__clang__)) && !defined(_MSC_VER)
        if (text.size() - i >= 128 && __builtin_cpu_supports("avx2"))
            i = asciiEndAvx2(text, i);
        else
#endif
            i = asciiEnd(text, i);
    }
    return {};
}

Status container(binary::Limits& budget, std::size_t depth, std::uint64_t count) {
    if (depth >= Json::maxDepth || count > budget.elements)
        return fail("CBOR container limit exceeded");
    budget.elements -= static_cast<std::size_t>(count);
    return {};
}

Result<double> finiteNumber(double value) {
    if (!std::isfinite(value)) return fail("Non-finite CBOR number");
    return value;
}

struct Encoder {
    binary::Writer output;

    Status byte(unsigned n) {
        const char c = static_cast<char>(n);
        return output.append({&c, 1});
    }

    Status bigEndian(std::uint64_t n, unsigned width) {
        char bytes[8];
        for (unsigned i = 0; i < width; ++i)
            bytes[width - 1 - i] = static_cast<char>(n >> (8 * i));
        return output.append({bytes, width});
    }

    Status head(unsigned major, std::uint64_t n) {
        if (n < 24) return byte((major << 5) | static_cast<unsigned>(n));
        const unsigned power = n <= UINT8_MAX ? 0 : n <= UINT16_MAX ? 1 : n <= UINT32_MAX ? 2 : 3;
        if (auto status = byte((major << 5) | (24 + power)); !status) return status;
        return bigEndian(n, 1u << power);
    }

    Status text(std::string_view s) {
        if (auto status = head(3, s.size()); !status) return status;
        if (auto status = validateText(s); !status) return status;
        return output.append(s);
    }

    template<class Float> Result<bool> exact(double v, unsigned tag) {
        if (std::abs(v) > static_cast<double>(std::numeric_limits<Float>::max())) return false;
        const auto narrowed = static_cast<Float>(v);
        if (static_cast<double>(narrowed) != v) return false;
        using Bits = std::conditional_t<sizeof(Float) == 2, std::uint16_t, std::uint32_t>;
        if (auto status = byte(tag); !status) return std::unexpected(std::move(status).error());
        if (auto status = bigEndian(std::bit_cast<Bits>(narrowed), sizeof(Float)); !status)
            return std::unexpected(std::move(status).error());
        return true;
    }

    Status write(const Json::Value& node, std::size_t depth) {
        return std::visit([&]<typename T>(const T& v) -> Status {
            if constexpr (std::same_as<T, std::nullptr_t>) return byte(0xf6);
            else if constexpr (std::same_as<T, bool>) return byte(v ? 0xf5 : 0xf4);
            else if constexpr (std::same_as<T, std::uint64_t>) return head(0, v);
            else if constexpr (std::same_as<T, std::int64_t>) {
                if (v >= 0) return head(0, static_cast<std::uint64_t>(v));
                return head(1, static_cast<std::uint64_t>(-(v + 1)));
            } else if constexpr (std::same_as<T, double>) {
                if (auto number = finiteNumber(v); !number) return std::unexpected(std::move(number).error());
#if defined(__STDCPP_FLOAT16_T__) && __has_include(<stdfloat>)
                auto half = exact<std::float16_t>(v, 0xf9);
                if (!half) return std::unexpected(std::move(half).error());
                if (*half) return {};
#endif
                auto single = exact<float>(v, 0xfa);
                if (!single) return std::unexpected(std::move(single).error());
                if (*single) return {};
                if (auto status = byte(0xfb); !status) return status;
                return bigEndian(std::bit_cast<std::uint64_t>(v), 8);
            } else if constexpr (std::same_as<T, std::string>) return text(v);
            else {
                if (auto status = container(output.limits, depth, v.size()); !status) return status;
                if constexpr (std::same_as<T, Json::Array>) {
                    if (auto status = head(4, v.size()); !status) return status;
                    for (const auto& child : v)
                        if (auto status = write(child, depth + 1); !status) return status;
                } else {
                    if (auto status = head(5, v.size()); !status) return status;
                    for (const auto& [key, child] : v) {
                        if (auto status = text(key); !status) return status;
                        if (auto status = write(child, depth + 1); !status) return status;
                    }
                }
                return {};
            }
        }, node.data);
    }
};

struct Decoder {
    binary::Reader input;

    Result<unsigned> byte() {
        auto bytes = input.take(1);
        if (!bytes) return std::unexpected(std::move(bytes).error());
        return static_cast<unsigned char>(bytes->front());
    }

    Result<std::uint64_t> bigEndian(unsigned width) {
        auto bytes = input.take(width);
        if (!bytes) return std::unexpected(std::move(bytes).error());
        std::uint64_t n = 0;
        for (char c : *bytes) n = (n << 8) | static_cast<unsigned char>(c);
        return n;
    }

    Result<std::uint64_t> argument(unsigned info) {
        if (info < 24) return info;
        if (info > 27) return fail("Invalid CBOR additional information");
        return bigEndian(1u << (info - 24));
    }

    bool end() {
        if (!input.bytes.starts_with('\xff')) return false;
        input.bytes.remove_prefix(1);
        return true;
    }

    Result<std::string_view> chunk(unsigned initial) {
        if ((initial >> 5) != 3) return fail("Expected CBOR text");
        auto size = argument(initial & 31);
        if (!size) return std::unexpected(std::move(size).error());
        if (*size > input.bytes.size()) return fail("Truncated CBOR text");
        auto s = input.take(static_cast<std::size_t>(*size));
        if (!s) return s;
        if (auto status = validateText(*s); !status) return std::unexpected(std::move(status).error());
        return s;
    }

    Result<std::string> text(unsigned initial) {
        if (initial != 0x7f) {
            auto s = chunk(initial);
            if (!s) return std::unexpected(std::move(s).error());
            return std::string(*s);
        }
        std::string result;
        while (!end()) {
            auto tag = byte();
            if (!tag) return std::unexpected(std::move(tag).error());
            auto s = chunk(*tag);
            if (!s) return std::unexpected(std::move(s).error());
            result.append(*s);
        }
        return result;
    }

    template<class F>
    Status entries(unsigned info, std::size_t depth, unsigned minBytes, F next) {
        if (info == 31) {
            if (auto status = container(input.limits, depth, 0); !status) return status;
            while (!end()) {
                if (auto status = container(input.limits, depth, 1); !status) return status;
                if (auto status = next(); !status) return status;
            }
        } else {
            auto count = argument(info);
            if (!count) return std::unexpected(std::move(count).error());
            if (*count > input.bytes.size() / minBytes) return fail("Truncated CBOR container");
            if (auto status = container(input.limits, depth, *count); !status) return status;
            for (std::uint64_t i = 0; i < *count; ++i)
                if (auto status = next(); !status) return status;
        }
        return {};
    }

    Result<double> half() {
        auto bits = bigEndian(2);
        if (!bits) return std::unexpected(std::move(bits).error());
        const int exponent = static_cast<int>((*bits >> 10) & 31);
        const unsigned fraction = *bits & 1023;
        if (exponent == 31) return fail("Non-finite CBOR number");
        const double n = exponent ? std::ldexp(1024 + fraction, exponent - 25)
                                  : std::ldexp(fraction, -24);
        return *bits & 0x8000 ? -n : n;
    }

    Result<Json::Value> read(std::size_t depth) {
        auto initial = byte();
        if (!initial) return std::unexpected(std::move(initial).error());
        const unsigned info = *initial & 31;
        switch (*initial >> 5) {
        case 0: return argument(info);
        case 1: {
            auto n = argument(info);
            if (!n) return std::unexpected(std::move(n).error());
            if (*n > INT64_MAX) return fail("CBOR integer out of range");
            return -1 - static_cast<std::int64_t>(*n);
        }
        case 3: return text(*initial);
        case 4: {
            Json::Array array;
            auto status = entries(info, depth, 1, [&]() -> Status {
                auto child = read(depth + 1);
                if (!child) return std::unexpected(std::move(child).error());
                array.push_back(std::move(*child));
                return {};
            });
            if (!status) return std::unexpected(std::move(status).error());
            return array;
        }
        case 5: {
            Json::Object object;
            auto status = entries(info, depth, 2, [&]() -> Status {
                auto tag = byte();
                if (!tag) return std::unexpected(std::move(tag).error());
                auto key = text(*tag);
                if (!key) return std::unexpected(std::move(key).error());
                if (object.contains(*key)) return fail("Duplicate CBOR key");
                auto child = read(depth + 1);
                if (!child) return std::unexpected(std::move(child).error());
                object.emplace(std::move(*key), std::move(*child));
                return {};
            });
            if (!status) return std::unexpected(std::move(status).error());
            return object;
        }
        }
        switch (*initial) {
        case 0xf4: return false;
        case 0xf5: return true;
        case 0xf6: return nullptr;
        case 0xf9: return half();
        case 0xfa: {
            auto bits = bigEndian(4);
            if (!bits) return std::unexpected(std::move(bits).error());
            return finiteNumber(std::bit_cast<float>(static_cast<std::uint32_t>(*bits)));
        }
        case 0xfb: {
            auto bits = bigEndian(8);
            if (!bits) return std::unexpected(std::move(bits).error());
            return finiteNumber(std::bit_cast<double>(*bits));
        }
        default: return fail("Unsupported CBOR item");
        }
    }
};

}

Result<std::string> encodeCbor(const Json::Value& value) {
    Encoder encoder;
    if (auto status = encoder.write(value, 0); !status) return std::unexpected(std::move(status).error());
    return std::move(encoder.output.bytes);
}

Result<Json::Value> decodeCbor(std::string_view bytes) {
    if (bytes.size() > binary::maxBytes) return fail("CBOR input too large");
    Decoder decoder{{bytes}};
    auto value = decoder.read(0);
    if (!value) return value;
    if (!decoder.input.bytes.empty()) return fail("Trailing CBOR bytes");
    return value;
}

}
