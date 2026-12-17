#pragma once

#include <Alpha/Engine/FixedGraph.hpp>
#include <Alpha/Engine/GameLimits.hpp>

namespace Alpha::Engine {

using GameWriter = FixedWriter;
using GameReader = FixedReader;

template<unsigned Nodes = GameLimits::objects, unsigned Bytes = GameLimits::resourceBytes>
using GameGraph = FixedGraph<Nodes, Bytes>;

namespace GameArchive {
template<class T> consteval unsigned schema() { return fixedSchema<T>(); }

template<class T>
[[nodiscard]] Result<unsigned> save(void* buffer, unsigned capacity, const T& value) {
    return saveFixed(buffer, capacity, value);
}

template<class T>
[[nodiscard]] Status load(const void* buffer, unsigned size, T& value, unsigned maxDynamicBytes = ~0u) {
    return loadFixed(buffer, size, value, maxDynamicBytes);
}
}
}
