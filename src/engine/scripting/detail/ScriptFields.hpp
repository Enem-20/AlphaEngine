#pragma once

#include <Alpha/Engine/detail/RecordReflection.hpp>
#include <cstring>
#include <limits>
#include <string>

namespace Alpha::Engine::detail {

#if ALPHA_HAS_STATIC_REFLECTION
template<class T>
bool sceneField(T& field, double& value, bool write, bool* boolean) {
    using U = std::remove_cv_t<T>;
    constexpr bool isBool = std::is_same_v<U, bool>;
    if (!write) {
        if (boolean) *boolean = isBool;
        value = static_cast<double>(field);
        return true;
    }
    if constexpr (!std::is_const_v<T>) {
        if (boolean && *boolean != isBool) return false;
        if (!(value >= -__DBL_MAX__ && value <= __DBL_MAX__)) return false;
        if constexpr (isBool) {
            if (value != 0 && value != 1) return false;
        } else if constexpr (std::is_integral_v<T>) {
            constexpr double upper = static_cast<double>(1ull << (std::numeric_limits<T>::digits - 1)) * 2;
            constexpr double lower = std::is_signed_v<T> ? -upper : 0;
            if (value < lower || value >= upper || static_cast<double>(static_cast<T>(value)) != value) return false;
        } else if (value < -std::numeric_limits<T>::max() || value > std::numeric_limits<T>::max()) return false;
        field = static_cast<T>(value);
        return true;
    }
    return false;
}

template<class T, bool Widget=false> bool sceneFields(void* pointer, const char* component, const char* member,
                                  double& value, bool write, bool* boolean, const char** text, std::size_t* length) {
    using namespace std::meta;
    if constexpr (!Widget) {
        if (identifier_of(^^T) != component) return false;
    }
    if (!member) return true;
    static constexpr auto fields = std::define_static_array(
        nonstatic_data_members_of(^^T, access_context::unprivileged()));
    template for (constexpr auto field : fields) {
        if constexpr (has_identifier(field) && !is_bit_field(field) && (Widget || !binary::runtimeField(field))) {
            if constexpr (binary::runtimeField(field)) {
                if (write && identifier_of(field) == member) return false;
            }
            using U = binary::FieldType<field>;
            if constexpr (std::is_arithmetic_v<U>) {
                if (identifier_of(field) == member)
                    return !text && sceneField(static_cast<T*>(pointer)->[:field:], value, write, boolean);
            } else if constexpr (Widget && std::is_array_v<U> && std::is_same_v<std::remove_extent_t<U>,char>) {
                if (text && length && identifier_of(field) == member) {
                    auto& data = static_cast<T*>(pointer)->[:field:];
                    if (!write) {
                        *text = data;
                        *length = 0;
                        while (*length < sizeof(data) && data[*length]) ++*length;
                    } else {
                        if (!*text || *length >= sizeof(data) || std::strlen(*text) != *length) return false;
                        std::memcpy(data, *text, *length + 1);
                    }
                    return true;
                }
            } else if constexpr (std::is_same_v<U, std::string> ||
                                 requires(const U& s) { U::fixed_capacity; s.c_str(); s.max_size(); }) {
                if (text && length && identifier_of(field) == member) {
                    auto& data = static_cast<T*>(pointer)->[:field:];
                    if (!write) {
                        *text = data.c_str();
                        *length = data.size();
                    } else if constexpr (std::is_const_v<std::remove_reference_t<decltype(data)>>) return false;
                    else {
                        if (!*text || *length > data.max_size() || std::strlen(*text) != *length) return false;
                        data = *text;
                    }
                    return true;
                }
            }
        }
    }
    return false;
}
#endif

}
