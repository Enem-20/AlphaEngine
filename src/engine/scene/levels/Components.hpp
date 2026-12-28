#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <cmath>
#include <cstring>
#include <limits>
#include <type_traits>
#if ALPHA_EDITOR
#include <Alpha/Json/Json.hpp>
#include <optional>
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
#if ALPHA_EDITOR
    double value{};
    std::optional<std::string> text{};
    const char* literal() const { return text ? text->c_str() : nullptr; }
    bool operator==(const Property&) const = default;
    struct DocumentForm {
        std::string name;
        Alpha::Json::Value value;
    };
    DocumentForm documentForm() const {
        return {name, text ? Alpha::Json::Value(*text) : Alpha::Json::Value(value)};
    }
    Status readDocumentForm(DocumentForm form) {
        name = std::move(form.name);
        auto& data = form.value;
        text.reset();
        value = 0;
        if (auto* string = data.getIf<std::string>()) {
            if (string->contains('\0')) return fail("Invalid component text");
            text = std::move(*string);
        } else if (auto* number = data.getIf<double>()) value = *number;
        else if (auto* flag = data.getIf<bool>()) value = *flag;
        else if (auto* integer = data.getIf<std::int64_t>()) {
            if (*integer < -9007199254740991LL || *integer > 9007199254740991LL)
                text = std::to_string(*integer);
            else value = double(*integer);
        } else if (auto* integer = data.getIf<std::uint64_t>()) text = std::to_string(*integer);
        else return fail("Expected a component scalar");
        return {};
    }
#else
    bool string{};
    union {
        double value;
        const char* text;
    };
    constexpr Property() : name{}, value{} {}
    constexpr Property(PropertyName key, double number) : name(key), value(number) {}
    template<std::size_t N>
    constexpr Property(PropertyName key, const char (&literal)[N]) : name(key), string(true), text(literal) {}
    constexpr const char* literal() const { return string ? text : nullptr; }
#endif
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
