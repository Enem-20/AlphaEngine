#pragma once

#include <Alpha/Engine/Module.hpp>

#if ALPHA_DOCUMENT_FORMATS
#include <Alpha/Engine/Document.hpp>
#include <Alpha/Engine/detail/SettingsHints.hpp>
#include <new>

namespace Alpha::Engine {
namespace detail {

inline void fillSettingsDefaults(Json::Object& target, Json::Object defaults) {
    for (auto& [key, value] : defaults) {
        auto [entry, inserted] = target.try_emplace(key, std::move(value));
        if (inserted) continue;
        auto* nested = entry->second.getIf<Json::Object>();
        auto* fallback = value.getIf<Json::Object>();
        if (nested && fallback) fillSettingsDefaults(*nested, std::move(*fallback));
    }
}

template<class T>
Result<T> decodeSettings(std::string_view bytes) {
    auto input = Json::Codec{}.parse(bytes);
    if (!input) return std::unexpected(std::move(input).error());
    auto* object = input->getIf<Json::Object>();
    if (!object) return fail("Expected a settings object");
    auto defaults = toValue(T{});
    if (!defaults) return std::unexpected(std::move(defaults).error());
    auto* fields = defaults->template getIf<Json::Object>();
    if (!fields) return fail("Expected settings defaults to be an object");
    fillSettingsDefaults(*object, std::move(*fields));
    auto next = fromValue<T>(*input);
    if (!next) return next;
    if constexpr (requires(T& value) { value.validate(); }) {
        if (Status valid = std::as_const(*next).validate(); !valid)
            return std::unexpected(std::move(valid).error());
    }
    return next;
}

template<class T>
void* prepareSettings(const char* data, std::size_t size, SettingText write, void* context) noexcept {
    auto reject = [&](std::string_view message) -> void* {
        write(context, message.data(), message.size());
        return nullptr;
    };
    auto value = decodeSettings<T>({data, size});
    if (!value) return reject(value.error());
    auto normalized = toValue(*value);
    if (!normalized) return reject(normalized.error());
    auto bytes = Json::Codec{}.serialize(*normalized);
    if (!bytes) return reject(bytes.error());
    auto* candidate = new (std::nothrow) T(std::move(*value));
    if (!candidate) return reject("Cannot allocate module settings");
    write(context, bytes->data(), bytes->size());
    return candidate;
}

}

template<class T>
consteval SettingsSection settingsSection() {
    static_assert(binary::reflected<T>);
    constexpr auto name = std::string_view{T::settingsKey};
    static_assert(!name.empty() && !name.contains('\0'), "Expected a nonempty settingsKey");
    constexpr auto key = std::define_static_string(name);
    SettingsSection result{key, detail::prepareSettings<T>, nullptr,
        [](void* value) noexcept { delete static_cast<T*>(value); }, detail::settingsHints<T>(key)};
    if constexpr (requires(T& t, void* state) { t.onApply(state); }) {
        result.notify = [](void* state, const void* value) noexcept {
            const auto& record = *static_cast<const T*>(value);
            static_assert(noexcept(record.onApply(state)) && std::same_as<decltype(record.onApply(state)), void>);
            record.onApply(state);
        };
    } else if constexpr (requires(T& t) { t.onApply(); }) {
        result.notify = [](void*, const void* value) noexcept {
            const auto& record = *static_cast<const T*>(value);
            static_assert(noexcept(record.onApply()) && std::same_as<decltype(record.onApply()), void>);
            record.onApply();
        };
    }
    return result;
}

}
#endif
