#pragma once

// Shared by hosted levels and freestanding cartridge tools. The template
// parameter names immutable scene data, never a pointer to a live ECS object.
namespace Alpha::Engine {
enum class SourceLookup { Ordered, Linear, Direct, Hash, Sorted };
using SourceResolver = unsigned (*)(unsigned);

namespace source_detail {
template<auto& Objects>
inline constexpr unsigned count = sizeof(Objects) / sizeof(Objects[0]);

template<auto& Objects> constexpr unsigned idAt(unsigned i) {
    if constexpr (requires { Objects[i].id; }) return Objects[i].id;
    else return Objects[i];
}
}

template<auto& Objects> consteval unsigned staticSourceSlot(unsigned id) {
    if (id) for (unsigned i = 0; i < source_detail::count<Objects>; ++i)
        if (source_detail::idAt<Objects>(i) == id) return i;
    return source_detail::count<Objects>;
}

namespace source_detail {
template<unsigned N> consteval auto slotType() {
    if constexpr (N <= 255) return static_cast<unsigned char>(0);
    else if constexpr (N <= 65535) return static_cast<unsigned short>(0);
    else return 0u;
}

struct Plan {
    SourceLookup kind;
    unsigned size{}, base{};
    unsigned probes{};
    bool fold{};
};

template<class T, unsigned N> struct Slots { T values[N]; };
template<class T> struct Slots<T, 0> {};

// Half-word folding costs a swap and XOR on 68000. The compiler can omit
// even that when the low bits already distribute the keys well.
constexpr unsigned hash(unsigned id, bool fold) { return fold ? id ^ (id >> 16) : id; }
constexpr unsigned capacity(unsigned n) {
    unsigned result = 1;
    while (result < n + n / 2) result *= 2;
    return result;
}

template<auto& Objects, bool Fixed>
consteval Plan choose() {
    constexpr auto n = count<Objects>;
    static_assert(n <= 0x40000000u);
    if constexpr (!n) return {SourceLookup::Linear};
    unsigned low = ~0u, high{};
    bool ordered = true;
    for (unsigned i = 0; i < n; ++i) {
        const auto id = idAt<Objects>(i);
        if (id < low) low = id;
        if (id > high) high = id;
        if (id != idAt<Objects>(0) + i) ordered = false;
    }
    if (ordered && low && high - low == n - 1) return {SourceLookup::Ordered, 0, low};
#if ALPHA_MEGADRIVE
    constexpr unsigned threshold = 16;
#else
    constexpr unsigned threshold = 8;
#endif
    if (!Fixed && n < threshold) return {SourceLookup::Linear};
    if (high - low < n + n / 2) return {SourceLookup::Direct, high - low + 1, low};
    constexpr auto size = capacity(n);
    Plan best{SourceLookup::Sorted, n};
    for (unsigned fold = 0; fold < 2; ++fold) {
        bool used[size]{};
        unsigned maxProbes = 1;
        for (unsigned i = 0; i < n; ++i) {
            auto at = hash(idAt<Objects>(i), fold) & (size - 1);
            unsigned probes = 1;
            while (used[at] && probes <= 4) {
                ++probes;
                at = (at + 1) & (size - 1);
            }
            if (probes > maxProbes) maxProbes = probes;
            if (maxProbes > 4) break;
            used[at] = true;
        }
        if (maxProbes <= 4 && (!best.probes || maxProbes < best.probes))
            best = {SourceLookup::Hash, size, 0, maxProbes, fold != 0};
        if (best.probes == 1) break;
    }
#if ALPHA_MEGADRIVE
    if (!Fixed && n < 18 && best.kind == SourceLookup::Sorted) return {SourceLookup::Linear};
#endif
    return best;
}

template<auto& Objects, bool Fixed>
struct Packed {
    static constexpr unsigned size = count<Objects>;
    static constexpr auto plan = choose<Objects, Fixed>();
    static constexpr auto kind = plan.kind;
    using Slot = decltype(slotType<size>());
    static constexpr unsigned bytes = plan.size * sizeof(Slot);
    static constexpr unsigned id(unsigned i) { return idAt<Objects>(i); }

    static consteval auto build() {
        Slots<Slot, plan.size> result{};
        if constexpr (kind == SourceLookup::Direct || kind == SourceLookup::Hash) {
            for (auto& slot : result.values) slot = Slot(size);
            for (unsigned i = 0; i < size; ++i) {
                unsigned at = id(i) - plan.base;
                if constexpr (kind == SourceLookup::Hash) {
                    at = hash(id(i), plan.fold) & (plan.size - 1);
                    while (result.values[at] != size) at = (at + 1) & (plan.size - 1);
                }
                result.values[at] = Slot(i);
            }
        } else if constexpr (kind == SourceLookup::Sorted) {
            // Bottom-up merge of slot numbers. No second copy of the keys
            // survives constant evaluation.
            for (unsigned i = 0; i < size; ++i) result.values[i] = Slot(i);
            Slots<Slot, plan.size> scratch{};
            for (unsigned width = 1; width < size; width *= 2) {
                for (unsigned start = 0; start < size; start += width * 2) {
                    const auto mid = start + width < size ? start + width : size;
                    const auto end = mid + width < size ? mid + width : size;
                    unsigned a = start, b = mid;
                    for (unsigned k = start; k < end; ++k) {
                        const bool left = a < mid && (b == end || id(result.values[a]) <= id(result.values[b]));
                        scratch.values[k] = result.values[left ? a++ : b++];
                    }
                }
                result = scratch;
            }
        }
        return result;
    }
    static inline constexpr auto slots = build();

    static constexpr unsigned find(unsigned key) {
        if constexpr (kind == SourceLookup::Ordered) {
            const auto i = key - plan.base;
            return i < size ? i : size;
        } else if constexpr (kind == SourceLookup::Direct) {
            const auto at = key - plan.base;
            if ((!plan.base && !key) || at >= plan.size) return size;
            return slots.values[at];
        } else if constexpr (kind == SourceLookup::Hash) {
            if (!key) return size;
            auto at = hash(key, plan.fold) & (plan.size - 1);
            // Every stored key was found within this many probes during
            // constant evaluation. A miss never scans a long cluster.
            for (unsigned i = 0; i < plan.probes; ++i) {
                const auto slot = slots.values[at];
                if (slot == size || id(slot) == key) return slot;
                at = (at + 1) & (plan.size - 1);
            }
        } else if constexpr (kind == SourceLookup::Sorted) {
            if (!key) return size;
            unsigned a{}, b = size;
            while (a < b) {
                const auto mid = (a + b) / 2;
                const unsigned slot = slots.values[mid];
                const auto current = id(slot);
                if (key == current) return slot;
                if (key < current) b = mid;
                else a = mid + 1;
            }
        } else if (key) {
            for (unsigned i = 0; i < size; ++i) if (id(i) == key) return i;
        }
        return size;
    }

    static constexpr SourceResolver view() {
        if constexpr (kind == SourceLookup::Linear) return nullptr;
        else return find;
    }
};
}

// Fixed requests a precomputed answer also for small sets of authored
// references. The default keeps tiny dynamic-only catalogues table-free.
template<auto& Objects, bool Fixed = false>
consteval auto makeSourceIndex() { return source_detail::Packed<Objects, Fixed>{}; }
}
