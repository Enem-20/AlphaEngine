#pragma once

#include <Alpha/Engine/detail/Records.hpp>
#include <cstdint>
#include <map>
#include <span>
#include <typeindex>
#include <unordered_map>

namespace Alpha::Engine::graph {

using Id = std::uint32_t;
using Path = std::vector<Id>;
inline constexpr std::size_t maxNodes = 1'000'000;
inline constexpr std::size_t maxDepth = 128;

struct Identity {
    const void* address;
    std::type_index type;
    bool operator==(const Identity&) const = default;
};
struct Hash {
    std::size_t operator()(const Identity& object) const noexcept {
        return std::hash<const void*>{}(object.address);
    }
};

template<class> inline constexpr bool sequence = false;
template<class T, class A> inline constexpr bool sequence<std::vector<T, A>> = !std::same_as<T, bool>;
template<class T, std::size_t N> inline constexpr bool sequence<std::array<T, N>> = true;
template<class T, std::size_t N> inline constexpr bool sequence<T[N]> = true;
template<class> inline constexpr bool optional = false;
template<class T> inline constexpr bool optional<std::optional<T>> = true;
template<class> inline constexpr bool tuple = false;
template<class... T> inline constexpr bool tuple<std::tuple<T...>> = true;
template<class A, class B> inline constexpr bool tuple<std::pair<A, B>> = true;

template<class T, class F> void children(T& value, F&& visit, Id select = 0xffffffffu) {
    using U = std::remove_cv_t<T>;
    if constexpr (sequence<U>) {
        if (select < std::size(value)) visit(select, value[select]);
        else if (select == 0xffffffffu) {
            Id index = 0;
            for (auto& item : value) visit(index++, item);
        }
    } else if constexpr (optional<U>) {
        if (value) visit(0, *value);
    } else if constexpr (tuple<U>) {
        [&]<std::size_t... I>(std::index_sequence<I...>) {
            (visit(Id(I), std::get<I>(value)), ...);
        }(std::make_index_sequence<std::tuple_size_v<U>>{});
#if ALPHA_HAS_STATIC_REFLECTION
    } else if constexpr (binary::reflected<U>) {
        static constexpr auto fields = binary::reflectedMembers<U>();
        Id index = 0;
        template for (constexpr auto m : fields) {
            using Field = binary::FieldType<m>;
            if constexpr (!std::is_reference_v<Field>) visit(index, value.[:m:]);
            ++index;
        }
#endif
    }
}

struct Subobjects {
    using Sink = std::function<void(const Identity&, const Path&)>;
    template<class T> static void scan(const T& value, Path& route, const Sink& match) {
        children(value, [&](Id index, const auto& child) {
            route.push_back(index);
            match({std::addressof(child), typeid(child)}, route);
            if (route.size() < maxDepth) scan(child, route, match);
            route.pop_back();
        });
    }
    template<class T> static const void* find(T& value, std::span<const Id> path,
                                              const std::type_info& expected, bool writable) {
        if (path.empty()) {
            if (expected != typeid(T) || (writable && std::is_const_v<T>)) return nullptr;
            return std::addressof(value);
        }
        const void* result{};
        children(value, [&](Id index, auto& child) {
            if (index == path.front()) result = find(child, path.subspan(1), expected, writable);
        }, path.front());
        return result;
    }
};

}
