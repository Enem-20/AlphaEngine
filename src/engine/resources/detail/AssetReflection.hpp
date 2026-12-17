#pragma once

#include <Alpha/Engine/Asset.hpp>
#include <Alpha/Engine/detail/NativeCall.hpp>
#include <array>
#include <vector>

namespace Alpha::Engine {

struct AssetField {
    const char* name;
    std::size_t (*count)(const void*) noexcept;
    NativeValue (*read)(const void*, std::size_t) noexcept;
};

struct AssetSchema {
    NativeType type;
    const AssetField* fields;
    std::size_t fieldCount;
};

namespace detail {
namespace native {
template<AssetType T> inline constexpr bool assetPath<AssetRef<T>> = true;
}

template<class T> struct AssetSequence { using Element = void; };
template<class T, std::size_t N> struct AssetSequence<std::array<T, N>> { using Element = T; };
template<class T, std::size_t N> struct AssetSequence<T[N]> { using Element = T; };
template<class T, class A> struct AssetSequence<std::vector<T, A>> { using Element = T; };
template<class T> using AssetElement = typename AssetSequence<std::remove_cv_t<T>>::Element;

template<class T> NativeValue assetValue(const T& input) noexcept {
    if constexpr (native::assetPath<T>) return assetValue(input.path);
    else if constexpr (std::same_as<T, std::string> || std::same_as<T, std::string_view>)
        return {.kind = NativeKind::String, .text = input.data(), .length = input.size()};
    else return native::value(input);
}

template<class T, auto field> constexpr AssetField assetField(const char* name) {
    using U = std::remove_cvref_t<decltype(std::declval<const T&>().*field)>;
    if constexpr (native::supported<U>()) {
        return {name, nullptr, [](const void* data, std::size_t) noexcept {
            return assetValue(static_cast<const T*>(data)->*field);
        }};
    } else {
        return {name, [](const void* data) noexcept {
            return std::size(static_cast<const T*>(data)->*field);
        }, [](const void* data, std::size_t i) noexcept {
            return assetValue((static_cast<const T*>(data)->*field)[i]);
        }};
    }
}

#if ALPHA_HAS_STATIC_REFLECTION
template<class T> consteval bool assetMember(std::meta::info member) {
    using namespace std::meta;
    if (!has_identifier(member) || !is_public(member)) return false;
    const auto key = identifier_of(member);
    return key != "type" && key != "path" && key != "version" && key != "error" &&
           key != "reload" && !(std::same_as<T, AudioClip> && key == "frames");
}

template<class T, bool emitHints> consteval auto assetMembers() {
    using namespace std::meta;
    static constexpr auto members = std::define_static_array(members_of(^^T, access_context::unprivileged()));
    struct Table {
        std::array<AssetField, members.size()> fields{};
        std::array<NativeFunction, members.size()> methods{};
        std::size_t fieldCount{}, methodCount{};
        const char* hints{};
    } table;
    std::string hints;
    if constexpr (emitHints) {
        hints = "AlphaAPI1:asset\t";
        hints += T::assetType;
    }
    template for (constexpr auto member : members) {
        if constexpr (assetMember<T>(member)) {
            constexpr auto key = identifier_of(member);
            constexpr auto name = std::define_static_string(key);
            if constexpr (is_nonstatic_data_member(member) && !is_bit_field(member)) {
                using U = [:type_of(member):];
                using Element = AssetElement<U>;
                if constexpr (!std::is_reference_v<U> && !std::is_volatile_v<U> &&
                              (native::supported<U>() || native::supported<Element>())) {
                    table.fields[table.fieldCount++] = assetField<T, &[:member:]>(name);
                    if constexpr (emitHints) {
                        hints += "\nfield\t";
                        hints += key;
                        hints += '\t';
                        if constexpr (native::supported<U>()) hints += metadata::valueType(^^U);
                        else {
                            hints += metadata::valueType(^^Element);
                            hints += "[]";
                        }
                    }
                }
            } else if constexpr (is_function(member) && !is_static_member(member) && is_const(member)) {
                using R = [:return_type_of(member):];
                using V = native::Unwrap<R>;
                if constexpr (std::is_void_v<V> || native::supported<V>()) {
                    constexpr auto fn = native::function<member>(name);
                    if constexpr (fn.op == NativeOp::Method || fn.op == NativeOp::CheckedMethod) {
                        table.methods[table.methodCount++] = fn;
                        if constexpr (emitHints) {
                            hints += "\nmethod\t";
                            hints += key;
                            hints += '\t';
                            if constexpr (native::isResult<R>) hints += '?';
                            if constexpr (native::isResult<R> && std::is_void_v<V>) hints += "boolean";
                            else hints += metadata::valueType(^^V);
                            metadata::parameters(hints, member);
                        }
                    }
                }
            }
        }
    }
    if constexpr (emitHints) table.hints = std::define_static_string(hints);
    return table;
}

template<class T, bool metadata> const AssetSchema* describeAsset() noexcept {
    constexpr bool named = requires {
        typename std::integral_constant<std::size_t, std::char_traits<char>::length(T::assetType)>;
    };
    constexpr auto table = assetMembers<T, metadata && named>();
    if constexpr (metadata && named) {
        [[gnu::used]] static constexpr auto hints = table.hints;
    }
    static constexpr auto fields = std::define_static_array(std::span(table.fields).first(table.fieldCount));
    static constexpr auto methods = std::define_static_array(std::span(table.methods).first(table.methodCount));
    static const AssetSchema schema{{T::assetType, methods.data(), methods.size()}, fields.data(), fields.size()};
    return &schema;
}
#endif

}
}
