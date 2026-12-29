#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Engine/detail/FixedBytes.hpp>
#include <cstdint>
#include <cstring>
#include <span>

namespace Alpha::Engine::detail {
// Each edit copies a prefix, removes bytes from the base and writes literals.
// The tag holds the literal count, a resize flag and the final-edit flag.
// Counts use unsigned LEB128 except for short literals. The unchanged suffix
// is implicit. The caller owns both lengths and the object checksums.
class WorldDelta {
    using Byte = unsigned char;
    using Bytes = std::span<const Byte>;
    using Buffer = std::span<Byte>;
    static constexpr unsigned extended = 63, resize = 64, last = 128;
    static_assert(sizeof(unsigned) == 4);

    static bool overlaps(Bytes a, Bytes b) {
        if (a.empty() || b.empty()) return false;
        const auto x = reinterpret_cast<std::uintptr_t>(a.data());
        const auto y = reinterpret_cast<std::uintptr_t>(b.data());
        return x < y ? y - x < a.size() : x - y < b.size();
    }
    struct Edit { unsigned remove, insert; };
    static unsigned common(const Byte* a, const Byte* b, unsigned n) {
        unsigned i{};
        while (n - i >= 4 && fixed_detail::read<unsigned>(a + i) == fixed_detail::read<unsigned>(b + i))
            i += 4;
        while (i < n && a[i] == b[i]) ++i;
        return i;
    }

    // Search for a four-byte anchor after a replacement, deletion or
    // insertion. Also check the alignment implied by the final lengths.
    // Every step searched consumes at least one byte of the chosen edit.
    static Edit change(Bytes a, Bytes b) {
        const unsigned n = unsigned(a.size()), m = unsigned(b.size());
        auto match = [&](unsigned x, unsigned y) {
            return fixed_detail::read<unsigned>(a.data() + x) == fixed_detail::read<unsigned>(b.data() + y);
        };
        const unsigned small = n < m ? n : m;
        if (small >= 4) {
            for (unsigned i = 1; i <= (n > m ? n : m) - 4; ++i) {
                if (i <= small - 4 && match(i, i)) return {i, i};
                if (i <= n - 4 && match(i, 0)) return {i, 0};
                if (i <= m - 4 && match(0, i)) return {0, i};
                if (n != m && i <= small - 4) {
                    const unsigned x = n - small + i, y = m - small + i;
                    if (match(x, y)) return {x, y};
                }
            }
        }
        return {n, m};
    }
    struct Writer {
        Byte* data;
        unsigned limit, used{};
        bool byte(unsigned value) {
            if (used == limit) return false;
            if (data) data[used] = Byte(value);
            ++used;
            return true;
        }
        bool count(unsigned value) {
            while (value >= 128) {
                if (!byte(value | 128)) return false;
                value >>= 7;
            }
            return byte(value);
        }
        bool write(Bytes a, Bytes b) {
            if (a.size() > ~0u || b.size() > ~0u) return false;
            unsigned n = unsigned(a.size()), m = unsigned(b.size());
            while (n && m && a[n - 1] == b[m - 1]) { --n; --m; }
            a = a.first(n);
            b = b.first(m);
            while (!a.empty() || !b.empty()) {
                const unsigned keep = common(a.data(), b.data(), unsigned(a.size() < b.size() ? a.size() : b.size()));
                a = a.subspan(keep);
                b = b.subspan(keep);
                const auto [drop, put] = change(a, b);
                unsigned tag = put < extended ? put : extended;
                if (drop != put) tag |= resize;
                if (drop == a.size() && put == b.size()) tag |= last;
                if (keep < 128 && put < extended && drop == put) {
                    if (limit - used < 2 + put) return false;
                    if (data) {
                        data[used] = Byte(keep);
                        data[used + 1] = Byte(tag);
                    }
                    used += 2;
                } else if (!count(keep) || !byte(tag) || (put >= extended && !count(put)) ||
                           (drop != put && !count(drop)) || put > limit - used) return false;
                if (data && put) fixed_detail::copyBytes(data + used, b.data(), put);
                used += put;
                a = a.subspan(drop);
                b = b.subspan(put);
            }
            return true;
        }
    };

    static bool count(Bytes& src, unsigned& value) {
        value = 0;
        for (unsigned shift = 0; shift <= 28 && !src.empty(); shift += 7) {
            const unsigned byte = src.front();
            src = src.subspan(1);
            if (shift == 28 && byte > 15) return false;
            value |= (byte & 127) << shift;
            if (byte < 128) return !shift || byte;
        }
        return false;
    }
    static bool read(Bytes base, Bytes patch, unsigned remaining, Byte* dest) {
        bool first = true;
        while (!patch.empty()) {
            unsigned keep = patch.front();
            if (keep < 128) patch = patch.subspan(1);
            else if (!count(patch, keep)) return false;
            if ((!first && !keep) || patch.empty()) return false;
            first = false;
            const unsigned tag = patch.front();
            patch = patch.subspan(1);
            unsigned put = tag & extended;
            if (put == extended && (!count(patch, put) || put < extended)) return false;
            unsigned drop = put;
            if ((tag & resize) && (!count(patch, drop) || drop == put)) return false;
            if ((!drop && !put) || keep > base.size() || drop > base.size() - keep ||
                keep > remaining || put > remaining - keep || put > patch.size()) return false;
            if (dest) {
                if (keep) fixed_detail::copyBytes(dest, base.data(), keep);
                if (put) fixed_detail::copyBytes(dest + keep, patch.data(), put);
                dest += keep + put;
            }
            base = base.subspan(keep + drop);
            patch = patch.subspan(put);
            remaining -= keep + put;
            if (tag & last) {
                if (!patch.empty() || base.size() != remaining) return false;
                if (dest && remaining) fixed_detail::copyBytes(dest, base.data(), remaining);
                return true;
            }
        }
        return false;
    }

  public:
    // An unrepresentable size saturates so the caller can store a full object.
    static unsigned size(Bytes base, Bytes value) {
        Writer writer{nullptr, ~0u};
        return writer.write(base, value) ? writer.used : ~0u;
    }
    // For disposable staging buffers. An overflow may leave a partial edit.
    static unsigned tryEncode(Bytes base, Bytes value, Buffer output) {
        if (output.size() > ~0u || overlaps(base, output) || overlaps(value, output)) return ~0u;
        Writer writer{output.data(), unsigned(output.size())};
        return writer.write(base, value) ? writer.used : ~0u;
    }
    [[nodiscard]] static Status encode(Bytes base, Bytes value, Buffer output) {
        const auto written = tryEncode(base, value, output);
        if (written == ~0u || written != output.size()) return fail("Delta size");
        return {};
    }
  private:
    template<bool Staged>
    static Status decode(Bytes base, Bytes patch, Buffer output) {
        if (base.size() > ~0u || patch.size() > ~0u || output.size() > ~0u) return fail("Delta size");
        if (patch.empty()) {
            if (base.size() != output.size()) return fail("Delta size");
            if (!base.empty()) std::memmove(output.data(), base.data(), base.size());
            return {};
        }
        if (overlaps(base, output) || overlaps(patch, output)) return fail("Delta buffer");
        if constexpr (!Staged) {
            if (!read(base, patch, unsigned(output.size()), nullptr)) return fail("Bad world delta");
            if (output.empty()) return {};
        }
        if (!read(base, patch, unsigned(output.size()), output.data())) return fail("Bad world delta");
        return {};
    }
  public:
    // A caller-owned destination must remain intact on a malformed edit.
    [[nodiscard]] static Status apply(Bytes base, Bytes patch, Buffer output) {
        return decode<false>(base, patch, output);
    }
    // Scratch storage is never published on error. Validate each run as
    // it is copied instead of parsing the same edit twice.
    [[nodiscard]] static Status applyToScratch(Bytes base, Bytes patch, Buffer scratch) {
        return decode<true>(base, patch, scratch);
    }
};
} // namespace Alpha::Engine::detail
