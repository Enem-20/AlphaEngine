#pragma once

#include <Alpha/Engine/detail/FieldVisitor.hpp>
#include <Alpha/Engine/detail/ScriptFields.hpp>

namespace Alpha::Engine::Authoring {
template<class T> requires std::is_enum_v<T>
constexpr void visitEnumerators(auto&& visit) {
    detail::visitEnumerators<T>(visit);
}

#if ALPHA_HAS_STATIC_REFLECTION
struct PropertyAccess {
    double& value;
    bool write;
    bool* boolean;
    const char** text;
    std::size_t* length;
    template <class T> bool access(T& data, const char* key) {
        return key && detail::sceneFields<T, true>(&data, nullptr, key, value, write, boolean, text, length);
    }
    bool number(double n, bool flag = false) {
        if (text || write)
            return false;
        if (boolean)
            *boolean = flag;
        value = n;
        return true;
    }
    bool string(std::string_view s) {
        if (write || !text || !length)
            return false;
        *text = s.data() ? s.data() : "";
        *length = s.size();
        return true;
    }
    std::string_view input() const {
        return text && length && *text ? std::string_view(*text, *length) : std::string_view{};
    }
    bool index(int size, int first = 1) const {
        return write && !text && (!boolean || !*boolean) && value >= first && value <= size &&
               value == int(value);
    }
};
#endif
}
