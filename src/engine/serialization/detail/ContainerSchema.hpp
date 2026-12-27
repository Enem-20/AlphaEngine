#pragma once

#include <cstddef>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Alpha::Engine::binary {

enum class ContainerKind { None, Sequence, Map, Set };

struct ContainerSchema {
    ContainerKind kind{};
    char tag{};
    std::size_t overhead{};
};

template<class T> inline constexpr ContainerSchema containerSchema{};
template<class... A> inline constexpr ContainerSchema containerSchema<std::vector<A...>>{ContainerKind::Sequence, 'v'};
template<class... A> inline constexpr ContainerSchema containerSchema<std::map<A...>>{ContainerKind::Map, 'm', 4 * sizeof(void*)};
template<class... A> inline constexpr ContainerSchema containerSchema<std::unordered_map<A...>>{ContainerKind::Map, 'M', 4 * sizeof(void*)};
template<class... A> inline constexpr ContainerSchema containerSchema<std::set<A...>>{ContainerKind::Set, 't', 4 * sizeof(void*)};
template<class... A> inline constexpr ContainerSchema containerSchema<std::unordered_set<A...>>{ContainerKind::Set, 'T', 4 * sizeof(void*)};

template<class T> concept Container = containerSchema<T>.kind != ContainerKind::None;
template<class T> inline constexpr bool sequence = containerSchema<T>.kind == ContainerKind::Sequence;
template<class T> inline constexpr bool mapping = containerSchema<T>.kind == ContainerKind::Map;
template<class T> inline constexpr bool set = containerSchema<T>.kind == ContainerKind::Set;
template<Container T> inline constexpr auto elementCost = sizeof(typename T::value_type) + containerSchema<T>.overhead;

}
