#pragma once

#include <cstdint>
#include <cstring>
#if !ALPHA_PS1
#include <bit>
#endif

namespace Alpha::Engine::fixed_detail {
using Byte = unsigned char;

#if ALPHA_PS1 && defined(__MIPSEL__) && defined(__GNUC__)
// Packed records frequently start one byte after a flag. Tell GCC about
// both the aliasing and the alignment so it emits R3000 LWL/LWR or SWL/SWR.
using UnalignedWord [[gnu::aligned(1), gnu::may_alias]] = std::uint32_t;
#endif

inline constexpr bool nativeWords =
#if ALPHA_PS1
    true;
#else
    std::endian::native == std::endian::little;
#endif

template<class U> inline U read(const Byte* data) noexcept {
    U value = 0;
#if ALPHA_PS1 && defined(__MIPSEL__) && defined(__GNUC__)
    if constexpr (sizeof(U) == 4) return *reinterpret_cast<const UnalignedWord*>(data);
#elif !ALPHA_PS1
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
#if ALPHA_PS1 && defined(__MIPSEL__) && defined(__GNUC__)
    if constexpr (sizeof(U) == 4) {
        *reinterpret_cast<UnalignedWord*>(data) = value;
        return;
    }
#elif !ALPHA_PS1
    if constexpr (std::endian::native == std::endian::little) {
        std::memcpy(data, &value, sizeof(U));
        return;
    }
#endif
    for (unsigned i = 0; i < sizeof(U); ++i)
        data[i] = static_cast<Byte>(value >> (8 * i));
}

// Non-overlapping byte ranges. Avoid a libc call for each short literal
// and handle the unaligned prefix and suffix of packed records on PS1.
inline void copyBytes(void* output, const void* input, unsigned n) noexcept {
#if ALPHA_PS1 && defined(__MIPSEL__) && defined(__GNUC__)
    auto* dest = static_cast<Byte*>(output);
    auto* src = static_cast<const Byte*>(input);
    while (n >= 4) {
        write(dest, read<unsigned>(src));
        dest += 4;
        src += 4;
        n -= 4;
    }
    while (n--) *dest++ = *src++;
#else
    std::memcpy(output, input, n);
#endif
}

// The archive is little-endian and may start at an odd address. A reflected
// record of 32-bit words needs just one bounds check on either CPU.
inline void copyWords(void* output, const void* input, unsigned n) noexcept {
    if constexpr (nativeWords) copyBytes(output, input, n);
    else {
        auto* dest = static_cast<Byte*>(output);
        auto* src = static_cast<const Byte*>(input);
        for (unsigned i = 0; i < n; i += 4) {
            dest[i] = src[i + 3];
            dest[i + 1] = src[i + 2];
            dest[i + 2] = src[i + 1];
            dest[i + 3] = src[i];
        }
    }
}
} // namespace Alpha::Engine::fixed_detail
