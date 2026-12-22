#pragma once

#if !ALPHA_PS1
#include <Alpha/Engine/Bindings.hpp>
#endif
#include <Alpha/Contracts/Result.hpp>
#if ALPHA_DOCUMENT_FORMATS
#  include <Alpha/Engine/Document.hpp>
#endif
#include <cstddef>
#include <cstdint>
#if ALPHA_DOCUMENT_FORMATS
#include <string_view>
#include <type_traits>
#endif

namespace Alpha::Engine {
struct NativeValue;
namespace detail {
enum class SettingsOp { Limit, Save, Reload };
using CopySetting = void (*)(void*, const NativeValue&) noexcept;
using SettingText = void (*)(void*, const char*, std::size_t) noexcept;

struct SettingsService {
    void* context;
    std::uint32_t (*limit)(void*) noexcept;
    bool (*restart)(void*) noexcept;
    const char* (*request)(void*, SettingsOp, std::uint32_t) noexcept;
    const char* (*property)(void*, const char*, std::size_t, const NativeValue&, CopySetting, void*) noexcept = nullptr;
    bool (*snapshot)(void*, SettingText, void*) noexcept = nullptr;
    bool (*apply)(void*, const char*, std::size_t, SettingText, void*) noexcept = nullptr;
    bool (*section)(void*, const char*, std::size_t, SettingText, void*) noexcept = nullptr;
};

#if ALPHA_PS1
class ConsoleSettings {
    char slot_[12] = "SET";
#if __has_include(<string>)
    std::string lastError_;
#endif
    std::uint32_t fps_{};
    unsigned interval_{};
    bool closed_{};
    [[nodiscard]] Status setLimit(std::uint32_t fps) noexcept;
    [[nodiscard]] Status request(SettingsOp op, std::uint32_t fps) noexcept;
public:
    const SettingsService service;
    ConsoleSettings() noexcept;
    ConsoleSettings(const ConsoleSettings&) = delete;
    ConsoleSettings& operator=(const ConsoleSettings&) = delete;
    [[nodiscard]] Status configure(const char* title, std::uint32_t fps) noexcept;
    void close() noexcept { closed_ = true; }
    unsigned interval() const noexcept { return interval_; }
};
#endif
}

class Settings {
public:
    explicit Settings(const detail::SettingsService* service) noexcept : service_(service) {}
    std::uint32_t maxFps() const noexcept { return service_ ? service_->limit(service_->context) : 0; }
    bool restartRequired() const noexcept { return service_ && service_->restart(service_->context); }
    [[nodiscard]] Status setMaxFps(std::uint32_t fps) const { return request(detail::SettingsOp::Limit, fps); }
    [[nodiscard]] Status save() const { return request(detail::SettingsOp::Save); }
    [[nodiscard]] Status reload() const { return request(detail::SettingsOp::Reload); }
#if ALPHA_DOCUMENT_FORMATS
    template<class T> [[nodiscard]] Result<T> get() const {
        if (!service_ || !service_->section) return fail("Game settings unavailable");
        constexpr std::string_view key = T::settingsKey;
        std::string bytes;
        if (!service_->section(service_->context, key.data(), key.size(), copyText, &bytes))
            return fail(std::move(bytes));
        auto document = Json::Codec{}.parse(bytes);
        if (!document) return std::unexpected(std::move(document).error());
        return fromValue<T>(*document);
    }
    template<class T> [[nodiscard]] Status set(const T& section) const {
        if (!service_ || !service_->apply) return fail("Game settings unavailable");
        auto value = toValue(section);
        if (!value) return std::unexpected(std::move(value).error());
        constexpr std::string_view key = T::settingsKey;
        Json::Object patch;
        if constexpr (key == "graphics" || key == "performance" || key == "hotReload") {
            patch.emplace(key, std::move(*value));
        } else {
            Json::Object game;
            game.emplace(key, std::move(*value));
            patch.emplace("game", std::move(game));
        }
        auto text = Json::Codec{}.serialize(patch);
        if (!text) return std::unexpected(std::move(text).error());
        std::string error;
        if (!service_->apply(service_->context, text->data(), text->size(), copyText, &error))
            return fail(std::move(error));
        return {};
    }
    [[nodiscard]] Result<double> getNumber(std::string_view key) const {
        return get<double>(key, NativeKind::Number);
    }
    [[nodiscard]] Result<bool> getBool(std::string_view key) const {
        return get<bool>(key, NativeKind::Boolean);
    }
    [[nodiscard]] Result<std::string> getString(std::string_view key) const {
        return get<std::string>(key, NativeKind::String);
    }
    [[nodiscard]] Status setNumber(std::string_view key, double value) const {
        return set(key, {.kind = NativeKind::Number, .number = value});
    }
    [[nodiscard]] Status setBool(std::string_view key, bool value) const {
        return set(key, {.kind = NativeKind::Boolean, .boolean = value});
    }
    [[nodiscard]] Status setString(std::string_view key, std::string_view value) const {
        return set(key, {.kind = NativeKind::String, .text = value.data(), .length = value.size()});
    }
#endif
private:
    const detail::SettingsService* service_;
    Status request(detail::SettingsOp op, std::uint32_t value = 0) const {
        if (!service_) [[unlikely]] return fail("Settings unavailable");
        if (auto* error = service_->request(service_->context, op, value)) [[unlikely]] return fail(error);
        return {};
    }
#if ALPHA_DOCUMENT_FORMATS
    static void copyText(void* output, const char* data, std::size_t size) noexcept {
        static_cast<std::string*>(output)->assign(data, size);
    }
    template<class T> Result<T> get(std::string_view key, NativeKind kind) const {
        if (!service_ || !service_->property) return fail("Game settings unavailable");
        T result{};
        auto copy = [](void* output, const NativeValue& v) noexcept {
            auto& target = *static_cast<T*>(output);
            if constexpr (std::is_same_v<T, bool>) target = v.boolean;
            else if constexpr (std::is_same_v<T, double>) target = v.number;
            else target.assign(v.text, v.length);
        };
        if (auto* error = service_->property(service_->context, key.data(), key.size(), {kind}, copy, &result))
            return fail(error);
        return result;
    }
    Status set(std::string_view key, const NativeValue& value) const {
        if (!service_ || !service_->property) return fail("Game settings unavailable");
        if (auto* error = service_->property(service_->context, key.data(), key.size(), value, nullptr, nullptr))
            return fail(error);
        return {};
    }
#endif
};

}
