#include "core/SettingsState.hpp"

#include <algorithm>

namespace Alpha::Engine::detail {
namespace {

bool sectionName(std::string_view name) {
    static constexpr std::string_view reserved[]{
        "game", "graphics", "performance", "hotReload", "apply", "save", "reload", "maxFps", "setMaxFps",
        "restartRequired", "getNumber", "setNumber", "getBool", "setBool", "getString", "setString",
        "and", "break", "do", "else", "elseif", "end", "false", "for", "function", "goto", "if",
        "in", "local", "nil", "not", "or", "repeat", "return", "then", "true", "until", "while"
    };
    constexpr auto identifier = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789";
    return !name.empty() && !(name.front() >= '0' && name.front() <= '9') &&
           name.find_first_not_of(identifier) == std::string_view::npos && !std::ranges::contains(reserved, name);
}

void copyText(void* output, const char* bytes, std::size_t size) noexcept {
    static_cast<std::string*>(output)->assign(bytes, size);
}

}

Result<SettingsState::Update> SettingsState::prepare(Section section, Json::Object& game) {
    const auto& api = *section.api;
    const std::string name(api.name);
    auto& item = game.try_emplace(name, Json::Object{}).first->second;
    auto bytes = Json::Codec{}.serialize(item);
    if (!bytes) return fail(name + ": " + bytes.error());
    std::string response;
    auto* candidate = api.prepare(bytes->data(), bytes->size(), copyText, &response);
    if (!candidate) return fail(name + ": " + response);
    Update update{section, {candidate, api.release}};
    auto document = Json::Codec{}.parse(response);
    if (!document || !document->getIf<Json::Object>()) return fail("Invalid settings returned by " + name);
    item = std::move(*document);
    return update;
}

Status SettingsState::replace(std::span<const SettingsSection> previous,
                              std::span<const SettingsSection> next, void* state) {
    if (previous.empty() && next.empty()) return {};
    Mutation mutation(*this);
    if (!mutation) return fail("Recursive settings registration");
    auto registry = sections_;
    for (const auto& section : previous) registry.erase(section.name);
    Json::Object game;
    std::vector<Update> updates;
    for (const auto& api : next) {
        if (!sectionName(api.name)) return fail(std::string("Invalid or reserved settings section: ") + api.name);
        Section section{&api, state};
        if (!registry.emplace(api.name, section).second)
            return fail(std::string("Duplicate settings section: ") + api.name);
        if (auto it = current_.game.find(api.name); it != current_.game.end()) game.emplace(*it);
        auto update = prepare(section, game);
        if (!update) return std::unexpected(std::move(update).error());
        updates.emplace_back(std::move(*update));
    }
    std::unique_lock lock(properties_);
    sections_ = std::move(registry);
    for (auto& [key, value] : game) current_.game.insert_or_assign(key, std::move(value));
    mutation.release(std::move(lock));
    notify(updates);
    return {};
}

void SettingsState::notify(std::vector<Update>& updates) {
    if (updates.empty()) return;
    notifying_ = true;
    for (auto& update : updates) update.notify();
    updates.clear();
    notifying_ = false;
}

void SettingsState::disconnect() {
    Mutation mutation(*this);
    std::unique_lock lock(properties_);
    sections_.clear();
}

Result<std::vector<SettingsState::Update>> SettingsState::prepareChanges(GameSettings& next) const {
    std::vector<Update> updates;
    for (const auto& [name, section] : sections_) {
        const auto& current = current_.game.find(name)->second;
        if (auto item = next.game.find(name); item != next.game.end() && item->second == current) continue;
        auto candidate = prepare(section, next.game);
        if (!candidate) return std::unexpected(std::move(candidate).error());
        if (next.game.find(name)->second != current) updates.emplace_back(std::move(*candidate));
    }
    return updates;
}

namespace {
void mergeFields(Json::Object& target, const Json::Object& patch) {
    for (const auto& [key, value] : patch) {
        auto [entry, inserted] = target.try_emplace(key, value);
        if (inserted) continue;
        auto* object = entry->second.getIf<Json::Object>();
        const auto* fields = value.getIf<Json::Object>();
        if (object && fields) mergeFields(*object, *fields);
        else entry->second = value;
    }
}
}

void SettingsState::mergeSettings(Json::Object& target, const Json::Object& patch) {
    if (auto it = patch.find("hotReload"); it != patch.end()) {
        const auto* policy = it->second.getIf<Json::Object>();
        constexpr std::string_view keys[]{
            "enabled", "modules", "settings", "resources", "groups", "systems", "assets", "files"};
        if (policy && std::ranges::all_of(keys, [&](auto key) { return policy->contains(key); }))
            target.erase("hotReload");
    }
    mergeFields(target, patch);
}

Result<GameSettings> SettingsState::edited(const Json::Object& patch) const {
    auto document = toValue(snapshot());
    if (!document) return std::unexpected(std::move(document).error());
    mergeSettings(*document->getIf<Json::Object>(), patch);
    return fromValue<GameSettings>(*document);
}

bool SettingsState::read(void* context, SettingText write, void* output) noexcept {
    auto& self = *static_cast<SettingsState*>(context);
    auto document = toValue(self.snapshot());
    if (!document) {
        write(output, document.error().data(), document.error().size());
        return false;
    }
    auto bytes = Json::Codec{}.serialize(*document);
    const auto& text = bytes ? *bytes : bytes.error();
    write(output, text.data(), text.size());
    return bytes.has_value();
}

bool SettingsState::readSection(void* context, const char* name, std::size_t length,
                                SettingText write, void* output) noexcept {
    auto& self = *static_cast<SettingsState*>(context);
    const std::string_view key(name, length);
    auto bytes = [&]() -> Result<std::string> {
        if (key == VideoSettings::settingsKey || key == PerformanceSettings::settingsKey ||
            key == HotReloadSettings::settingsKey) {
            auto snapshot = self.snapshot();
            auto value = key == VideoSettings::settingsKey ? toValue(snapshot.graphics) :
                         key == HotReloadSettings::settingsKey ? toValue(snapshot.hotReload) : toValue(snapshot.performance);
            if (!value) return std::unexpected(std::move(value).error());
            return Json::Codec{}.serialize(*value);
        }
        std::shared_lock lock(self.properties_);
        auto section = self.current_.game.find(key);
        if (section == self.current_.game.end()) return fail("Missing game settings section: " + std::string(key));
        return Json::Codec{}.serialize(section->second);
    }();
    const auto& text = bytes ? *bytes : bytes.error();
    write(output, text.data(), text.size());
    return bytes.has_value();
}

bool SettingsState::edit(void* context, const char* data, std::size_t size,
                         SettingText write, void* output) noexcept {
    auto patch = Json::Codec{}.parse({data, size});
    if (!patch || !patch->getIf<Json::Object>()) {
        constexpr std::string_view message = "Expected a settings object";
        write(output, message.data(), message.size());
        return false;
    }
    auto& self = *static_cast<SettingsState*>(context);
    auto result = self.stage(std::move(*patch->getIf<Json::Object>()));
    if (!result) write(output, result.error().data(), result.error().size());
    return result.has_value();
}

}
