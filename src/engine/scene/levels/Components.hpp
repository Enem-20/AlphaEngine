#pragma once

#include <Alpha/Engine/Game.hpp>
#include <cmath>
#include <cstring>
#include <limits>
#include <type_traits>
#if ALPHA_EDITOR
#include <string>
#include <vector>
#endif

namespace Alpha::Engine::Levels {
#if ALPHA_EDITOR
using PropertyName = std::string;
#else
using PropertyName = const char*;
#endif

struct Property {
    PropertyName name;
    double value;
    bool matches(const char* key) const {
#if ALPHA_EDITOR
        return name == key;
#else
        return std::strcmp(name, key) == 0;
#endif
    }
};

struct Component {
    PropertyName type;
#if ALPHA_EDITOR
    std::vector<Property> fields;
    const char* name() const { return type.c_str(); }
    unsigned size() const { return unsigned(fields.size()); }
    std::string material{};
    const char* surface() const { return material.c_str(); }
#else
    const Property* fields;
    unsigned count;
    const char* name() const { return type; }
    unsigned size() const { return count; }
    const char* material{};
    const char* surface() const { return material; }
#endif
};

template <class T> bool assign(T& target, double value) {
    if (!std::isfinite(value) || value < std::numeric_limits<T>::lowest() ||
        value > std::numeric_limits<T>::max())
        return false;
    if constexpr (std::is_integral_v<T>) {
        if (std::trunc(value) != value || (sizeof(T) >= 8 && value >= double(std::numeric_limits<T>::max())))
            return false;
    }
    target = static_cast<T>(value);
    return true;
}

}
