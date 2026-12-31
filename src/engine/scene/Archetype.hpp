#pragma once

#include <Alpha/Contracts/Reflection.hpp>
#if ALPHA_HAS_STATIC_REFLECTION
#include <Alpha/Engine/TextStream.hpp>
#include <algorithm>
#include <array>
#endif
#include <concepts>
#include <span>
#include <tuple>
#include <type_traits>

namespace Alpha::Engine {
template<class T>
concept ArchetypeComponent = std::is_trivially_copyable_v<T> &&
    std::is_trivially_copy_assignable_v<T> && std::is_nothrow_default_constructible_v<T>;

namespace detail {
template<class F, class... T>
concept RowVisitor = sizeof...(T) > 0 && requires(F& visit, T&... values) {
    { visit(values...) } -> std::same_as<void>;
};

template<class T, class... All>
inline constexpr bool singleColumn = (0u + ... + unsigned(std::same_as<T, All>)) == 1;

#if !ALPHA_HAS_STATIC_REFLECTION
template<unsigned Capacity, class... T> struct ArchetypeColumns {};

template<unsigned Capacity, class T, class... Rest>
struct ArchetypeColumns<Capacity, T, Rest...> {
    using Type = T;
    T values[Capacity]{};
    [[no_unique_address]] ArchetypeColumns<Capacity, Rest...> rest;
};
#endif
}

// One dense table per component signature. The caller owns the logical slots,
// typically FixedScene::slot(object.id()). A row can move on erase or transfer.
template<unsigned Capacity, ArchetypeComponent... Components>
    requires (Capacity > 0 && sizeof...(Components) > 0 &&
              (detail::singleColumn<Components, Components...> && ...))
class Archetype {
    using Index = std::conditional_t<(Capacity <= 255), unsigned char,
                  std::conditional_t<(Capacity <= 65535), unsigned short, unsigned>>;
#if ALPHA_HAS_STATIC_REFLECTION
    // Preserve the natural order of packed signatures. When a field would
    // require padding, group the widest alignments first at compile time.
    struct Storage;
    consteval {
        using namespace std::meta;
        unsigned index = 0;
        std::array fields{
            data_member_spec(^^Components[Capacity], {.name = (TextStream<24>{} << "column" << index++).view()})...,
            data_member_spec(^^Index[Capacity], {.name = "rows"}),
            data_member_spec(^^Index[Capacity], {.name = "slots"}),
            data_member_spec(^^unsigned, {.name = "size"})
        };
        std::size_t offset = 0;
        for (auto member : fields) {
            if (offset % alignment_of(type_of(member))) {
#if defined(__ANDROID__) && defined(__GNUC__) && !defined(__clang__)
                // The NDK's ranges::sort instantiates a runtime introsort,
                // which cannot accept consteval-only std::meta::info.
                for (std::size_t i = 1; i < fields.size(); ++i) {
                    const auto key = fields[i];
                    const auto alignment = alignment_of(type_of(key));
                    auto j = i;
                    while (j && alignment_of(type_of(fields[j - 1])) < alignment) {
                        fields[j] = fields[j - 1];
                        --j;
                    }
                    fields[j] = key;
                }
#else
                std::ranges::sort(fields, std::ranges::greater{}, [](info f) { return alignment_of(type_of(f)); });
#endif
                break;
            }
            offset += size_of(type_of(member));
        }
        define_aggregate(^^Storage, fields);
    }
    template<class T> static consteval auto field() {
        using namespace std::meta;
        for (auto member : nonstatic_data_members_of(^^Storage, access_context::unchecked()))
            if (is_same_type(type_of(member), ^^T[Capacity]) && identifier_of(member).starts_with("column"))
                return member;
        return info{};
    }
    template<class T> static constexpr auto& values(auto& data) noexcept { return data.[:field<T>():]; }
#else
    struct Storage {
        detail::ArchetypeColumns<Capacity, Components...> columns;
        Index rows[Capacity]{};
        Index slots[Capacity]{};
        unsigned size{};
    };
    template<class T, class Columns>
    static constexpr auto& find(Columns& columns) noexcept {
        if constexpr (std::same_as<T, typename Columns::Type>) return columns.values;
        else return find<T>(columns.rest);
    }
    template<class T> static constexpr auto& values(auto& data) noexcept { return find<T>(data.columns); }
#endif
    Storage data_{}; // rows[slot] is row + 1, zero means absent

    constexpr void eraseRow(unsigned slot, unsigned row) noexcept {
        const auto last = --data_.size;
        if (row != last) {
            ((values<Components>(data_)[row] = values<Components>(data_)[last]), ...);
            data_.slots[row] = data_.slots[last];
            data_.rows[data_.slots[row]] = Index(row + 1);
        }
        data_.rows[slot] = 0;
    }

    template<class F, class... T> requires detail::RowVisitor<F, T...>
    static constexpr void scan(F& visit, unsigned first, unsigned end, T (&...columns)[Capacity]) {
        for (unsigned i = first; i < end; ++i)
            visit(columns[i]...);
    }

    template<class... T>
    static auto dispatch(auto& self, auto& jobs, auto& visit, unsigned grain) {
        // Jobs chooses the participant count, including adaptive and inline
        // execution. Keep each task a plain contiguous loop for vectorization.
        const auto n = self.data_.size;
        const auto blocks = n ? 1 + (n - 1) / grain : 0;
        return jobs.parallelFor(blocks, [&](unsigned block) {
            const auto first = block * grain;
            scan(visit, first, grain < n - first ? first + grain : n, values<T>(self.data_)...);
        });
    }

public:
    static constexpr unsigned capacity = Capacity;
    template<class T> static constexpr bool hasComponentType = (std::is_same_v<T, Components> || ...);

    constexpr unsigned size() const noexcept { return data_.size; }
    constexpr bool contains(unsigned slot) const noexcept { return slot < Capacity && data_.rows[slot]; }
    constexpr std::span<const Index> slots() const noexcept { return {data_.slots, data_.size}; }

    template<class T> requires hasComponentType<T>
    constexpr std::span<T> column() noexcept { return {values<T>(data_), data_.size}; }
    template<class T> requires hasComponentType<T>
    constexpr std::span<const T> column() const noexcept { return {values<T>(data_), data_.size}; }

    template<class T> requires hasComponentType<T>
    constexpr T* get(unsigned slot) noexcept {
        return contains(slot) ? &values<T>(data_)[data_.rows[slot] - 1] : nullptr;
    }
    template<class T> requires hasComponentType<T>
    constexpr const T* get(unsigned slot) const noexcept {
        return contains(slot) ? &values<T>(data_)[data_.rows[slot] - 1] : nullptr;
    }

    [[nodiscard]] constexpr bool insert(unsigned slot, const Components&... components) noexcept {
        if (slot >= Capacity || data_.rows[slot]) return false;
        ((values<Components>(data_)[data_.size] = components), ...);
        data_.slots[data_.size] = Index(slot);
        data_.rows[slot] = Index(++data_.size);
        return true;
    }

    [[nodiscard]] constexpr bool remove(unsigned slot) noexcept {
        if (!contains(slot)) return false;
        eraseRow(slot, data_.rows[slot] - 1);
        return true;
    }

    constexpr void clear() noexcept {
        while (data_.size) data_.rows[data_.slots[--data_.size]] = 0;
    }

    // Copy shared columns by type. Supply exactly the new columns in any order.
    // Failure leaves both tables intact.
    template<unsigned N, class... Other, class... Added>
    [[nodiscard]] constexpr bool moveTo(unsigned slot, Archetype<N, Other...>& destination,
                                        const Added&... added) noexcept {
        static_assert((0u + ... + unsigned(!hasComponentType<Other>)) == sizeof...(Added));
        if (!contains(slot)) return false;
        const auto row = data_.rows[slot] - 1;
        auto select = [&]<class T>() -> const T& {
            if constexpr (hasComponentType<T>) return values<T>(data_)[row];
            else return std::get<const T&>(std::tie(added...));
        };
        if (!destination.insert(slot, select.template operator()<Other>()...)) return false;
        eraseRow(slot, row);
        return true;
    }

    // Do not structurally modify this table until the call returns.
    template<class... T> requires (hasComponentType<T> && ...)
    constexpr void each(auto&& visit) { scan(visit, 0, data_.size, values<T>(data_)...); }
    template<class... T> requires (hasComponentType<T> && ...)
    constexpr void each(auto&& visit) const { scan(visit, 0, data_.size, values<T>(data_)...); }

    template<class... T> requires (hasComponentType<T> && ...)
    [[nodiscard]] auto parallelEach(auto& jobs, auto&& visit, unsigned grain = 2048) {
        return dispatch<T...>(*this, jobs, visit, grain ? grain : 2048);
    }
    template<class... T> requires (hasComponentType<T> && ...)
    [[nodiscard]] auto parallelEach(auto& jobs, auto&& visit, unsigned grain = 2048) const {
        return dispatch<T...>(*this, jobs, visit, grain ? grain : 2048);
    }
};
}
