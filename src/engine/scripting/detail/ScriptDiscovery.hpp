#pragma once

#include <Alpha/Engine/Script.hpp>
#include <Alpha/Engine/detail/SceneScriptDiscovery.hpp>
#include <Alpha/Engine/ModuleSettings.hpp>
#if ALPHA_HAS_STATIC_REFLECTION
#  include <Alpha/Engine/detail/NativeReflection.hpp>
#  if defined(ALPHA_NATIVE_METADATA)
#    include <Alpha/Engine/detail/NativeMetadata.hpp>
#  endif
#endif
#include <concepts>
#include <string_view>
#include <type_traits>
#include <vector>

namespace Alpha::Engine::detail::scripts {

struct Exports {
    std::vector<Behaviour> behaviours;
    std::vector<SettingsSection> settings;
    std::vector<NativeScript> nativeScripts;
    std::vector<NativeType> types;
    std::vector<NativeFunction> functions;
    std::vector<NativeConstant> constants;

    NativeExports bindings() const noexcept {
        return {types.data(), types.size(), functions.data(), functions.size(),
                constants.data(), constants.size()};
    }
};

template<class T>
void append(std::vector<Behaviour>& entries, const char* name) {
    if constexpr (Script<T>) entries.push_back(script<T>(name));
}

#if ALPHA_HAS_STATIC_REFLECTION
consteval std::string qualifiedName(std::meta::info symbol) {
    using namespace std::meta;
    std::string name(identifier_of(symbol));
    for (auto scope = parent_of(symbol); scope != (^^::); scope = parent_of(scope)) {
        if (!has_identifier(scope)) continue;
        name.insert(0, ".");
        name.insert(0, identifier_of(scope));
    }
    return name;
}

template<std::meta::info symbol, bool moduleApi = false>
void publish(Exports& out) {
    using namespace std::meta;
    constexpr auto name = std::define_static_string(qualifiedName(symbol));
    if constexpr (is_function(symbol)) {
        constexpr auto fn = native::function<symbol, moduleApi>(name);
        if constexpr (fn.op == NativeOp::Function || fn.op == NativeOp::CheckedFunction) {
#if defined(ALPHA_NATIVE_METADATA)
            [[gnu::used]] static constexpr auto metadataRecord = metadata::record<symbol>(qualifiedName(symbol));
#endif
            for (const auto& known : out.functions)
                if (fn.invoke == known.invoke && std::string_view(fn.name) == known.name) return;
            out.functions.push_back(fn);
        }
    } else if constexpr (is_enum_type(dealias(symbol))) {
        constexpr auto enumeration = dealias(symbol);
        if constexpr (is_enumerable_type(enumeration)) {
#if defined(ALPHA_NATIVE_METADATA)
            [[gnu::used]] static constexpr auto metadataRecord = metadata::record<enumeration>(qualifiedName(symbol));
#endif
            static constexpr auto values = std::define_static_array(enumerators_of(enumeration));
            template for (constexpr auto item : values) {
                constexpr auto key = std::define_static_string(
                    qualifiedName(symbol) + "." + std::string(identifier_of(item)));
                out.constants.push_back({key, native::value([:item:])});
            }
        }
    } else {
        using T = [:symbol:];
#if ALPHA_DOCUMENT_FORMATS
        if constexpr (requires { std::string_view{T::settingsKey}; }) {
            static constexpr auto section = settingsSection<T>();
            out.settings.push_back(section);
        } else
#endif
        if constexpr (!moduleApi && Script<T>) {
            constexpr auto key = std::define_static_string(identifier_of(symbol));
            append<T>(out.behaviours, key);
            if constexpr (std::is_copy_constructible_v<T> && std::is_nothrow_swappable_v<T>) {
#if defined(ALPHA_NATIVE_METADATA)
                [[gnu::used]] static constexpr auto metadataRecord =
                    metadata::recordType<T, true, true>(identifier_of(symbol));
#endif
                out.nativeScripts.push_back(scriptBinding<T>(native::describe<T, true>(key)));
            } else out.nativeScripts.emplace_back();
        } else {
#if defined(ALPHA_NATIVE_METADATA)
            [[gnu::used]] static constexpr auto metadataRecord = metadata::record<symbol>(qualifiedName(symbol));
#endif
            out.types.push_back(native::describe<T>(name));
        }
    }
}
#endif

}
