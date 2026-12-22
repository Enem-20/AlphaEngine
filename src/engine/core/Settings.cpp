#include "core/World.hpp"

#include <algorithm>
#include <bit>
#include <limits>
#include <cmath>
#include <mutex>

namespace Alpha::Engine {

Status detail::validateWorkers(std::size_t workers) {
    if (workers <= 256) return {};
    const auto maximum = std::max(256u, std::thread::hardware_concurrency());
    if (workers > maximum) return fail("performance.workers must be between 0 and " + std::to_string(maximum));
    return {};
}

Status detail::validateMsaa(std::uint32_t samples) {
    if (!std::has_single_bit(samples) || samples > 64)
        return fail("graphics.msaaSamples must be 1 (off), 2, 4, 8, 16, 32 or 64");
    return {};
}

namespace {

std::string_view backendKey(GraphicsOptions options) {
    using enum GraphicsBackend;
    switch (options.backend) {
    case Vulkan: return !options.timelineSemaphore && !options.synchronization2 ? "vk10" : "vulkan";
    case OpenGL: return "opengl";
    case OpenGL33: return "gl33";
    case OpenGL32: return "gl32";
    case OpenGL30: return "gl30";
    case OpenGL21: return "gl21";
    default: return "auto";
    }
}

Result<GraphicsOptions> validate(const GameSettings& settings) {
    if (auto status = settings.hotReload.validate(); !status)
        return std::unexpected(std::move(status).error());
    if (auto status = detail::validateWorkers(settings.performance.workers); !status)
        return std::unexpected(std::move(status).error());
    const auto& g = settings.graphics;
    if (auto status = detail::validateMsaa(g.msaaSamples); !status)
        return std::unexpected(std::move(status).error());
    constexpr auto maxSize = std::numeric_limits<int>::max();
    if (!g.width || !g.height || g.width > maxSize || g.height > maxSize)
        return fail("Invalid window size in graphics settings");
    if (g.presentMode != "auto") {
        if (auto mode = parsePresentMode(g.presentMode); !mode)
            return std::unexpected(std::move(mode).error());
    }
    return parseGraphics(g.backend);
}

void setMode(VideoSettings& g, PresentMode mode) {
    g.vsync = mode != PresentMode::Immediate;
    g.presentMode = mode == PresentMode::Mailbox ? "mailbox" : "auto";
}

#if ALPHA_DOCUMENT_FORMATS
Result<GameSettings> readDocumentSettings(const std::filesystem::path& path) {
    auto doc = loadFile<Value>(path);
    if (!doc) return std::unexpected(std::move(doc).error());
    auto* root = doc->getIf<Json::Object>();
    if (!root) return fail("Settings must be an object");
    auto defaults = toValue(GameSettings{});
    if (!defaults) return std::unexpected(std::move(defaults).error());
    for (auto& [section, value] : *defaults->getIf<Json::Object>()) {
        auto [it, added] = root->try_emplace(section, std::move(value));
        if (added) continue;
        auto* target = it->second.getIf<Json::Object>();
        if (!target) return fail("Expected settings object: " + section);
        target->merge(*value.getIf<Json::Object>());
    }
    return fromValue<GameSettings>(*doc);
}
#endif

struct Performance021 { std::size_t workers; };

template<class Performance>
struct LegacySettings {
    struct Video {
        std::string backend;
        bool vsync;
        std::string presentMode;
        std::uint32_t maxFps;
        bool fullscreen;
        std::uint32_t width, height;
    } graphics;
    Performance performance;
#if ALPHA_DOCUMENT_FORMATS
    Json::Object game;
#endif
};

template<class Performance>
Result<GameSettings> upgradeSettings(std::string_view bytes) {
    auto old = deserialize<LegacySettings<Performance>>(bytes);
    if (!old) return std::unexpected(std::move(old).error());
    GameSettings settings;
    auto& g = old->graphics;
    settings.graphics = {std::move(g.backend), g.vsync, std::move(g.presentMode),
                         g.maxFps, g.fullscreen, g.width, g.height};
    settings.performance.workers = old->performance.workers;
    if constexpr (requires { old->performance.adaptive; })
        settings.performance.adaptive = old->performance.adaptive;
#if ALPHA_DOCUMENT_FORMATS
    settings.game = std::move(old->game);
#endif
    return settings;
}

Result<GameSettings> readBinarySettings(const std::filesystem::path& path) {
    struct Settings034 {
        VideoSettings graphics;
        PerformanceSettings performance;
#if ALPHA_DOCUMENT_FORMATS
        Json::Object game;
#endif
    };
    auto bytes = readSaveFile(path);
    if (!bytes) return std::unexpected(std::move(bytes).error());
    if (bytes->starts_with(binary::header<Settings034>())) {
        auto old = deserialize<Settings034>(*bytes);
        if (!old) return std::unexpected(std::move(old).error());
        GameSettings next{std::move(old->graphics), old->performance};
#if ALPHA_DOCUMENT_FORMATS
        next.game = std::move(old->game);
#endif
        return next;
    }
    if (bytes->starts_with(binary::header<LegacySettings<PerformanceSettings>>()))
        return upgradeSettings<PerformanceSettings>(*bytes);
    if (bytes->starts_with(binary::header<LegacySettings<Performance021>>()))
        return upgradeSettings<Performance021>(*bytes);
    return deserialize<GameSettings>(*bytes);
}

}

Result<GameSettings> loadSettings(const std::filesystem::path& path) {
#if ALPHA_DOCUMENT_FORMATS
    auto format = fileFormat(path);
    if (!format) return std::unexpected(std::move(format).error());
    auto data = format->empty() ? readBinarySettings(path) : readDocumentSettings(path);
#else
    auto data = readBinarySettings(path);
#endif
    if (!data) return data;
    if (auto valid = validate(*data); !valid) return std::unexpected(std::move(valid).error());
    return data;
}

Status saveSettings(const std::filesystem::path& path, const GameSettings& settings) {
    if (auto valid = validate(settings); !valid) return std::unexpected(std::move(valid).error());
    return saveFile(path, settings);
}

Status Config::applySettings(const GameSettings& settings) {
    auto options = validate(settings);
    if (!options) return std::unexpected(std::move(options).error());
    graphics = *options;
    const auto& g = settings.graphics;
    width = g.width;
    height = g.height;
    fullscreen = g.fullscreen;
    maxFps = g.maxFps;
    msaaSamples = g.msaaSamples;
    presentMode = g.mode();
    workers = settings.performance.workers;
    adaptive = settings.performance.adaptive;
    hotReload = settings.hotReload;
#if ALPHA_DOCUMENT_FORMATS
    game = settings.game;
#endif
    return {};
}

namespace detail {

SettingsState::Mutation::Mutation(SettingsState& state) : state_(&state) {
    const auto thread = std::this_thread::get_id();
    std::unique_lock lock(state.properties_);
    if (state.writer_ == thread || (state.access_.onOwner() && state.notifying_)) {
        state_ = nullptr;
        return;
    }
    state.ready_.wait(lock, [&] { return state.writer_ == std::thread::id{}; });
    state.writer_ = thread;
}

SettingsState::Mutation::~Mutation() {
    if (state_) release(std::unique_lock(state_->properties_));
}

void SettingsState::Mutation::release(std::unique_lock<std::shared_mutex> lock) {
    auto* state = std::exchange(state_, nullptr);
    state->writer_ = {};
    lock.unlock();
    state->ready_.notify_one();
}

#if ALPHA_DOCUMENT_FORMATS
const char* SettingsState::property(void* context, const char* name, std::size_t length,
                                    const NativeValue& value, CopySetting copy, void* output) noexcept {
    if (!name || !length) return "Empty game setting key";
    auto& state = *static_cast<SettingsState*>(context);
    const std::string_view key(name, length);
    if (copy) {
        std::shared_lock lock(state.properties_);
        const auto it = state.current_.game.find(key);
        if (it == state.current_.game.end()) return "Missing game setting";
        const auto item = it->second;
        lock.unlock();
        NativeValue result{value.kind};
        if (value.kind == NativeKind::String && item.getIf<std::string>()) {
            const auto& text = *item.getIf<std::string>();
            result.text = text.data();
            result.length = text.size();
        } else if (value.kind == NativeKind::Boolean && item.getIf<bool>()) {
            result.boolean = *item.getIf<bool>();
        } else if (value.kind == NativeKind::Number) {
            auto number = fromValue<double>(item);
            if (!number) return "Expected a representable number";
            result.number = *number;
        } else return "Game setting type mismatch";
        copy(output, result);
        return nullptr;
    }
    if (state.access_.stopped()) return "Runtime is shut down";
    Value next;
    if (value.kind == NativeKind::String) next = std::string_view(value.text ? value.text : "", value.length);
    else if (value.kind == NativeKind::Boolean) next = value.boolean;
    else if (value.kind == NativeKind::Number && std::isfinite(value.number)) next = value.number;
    else return "Invalid game setting value";
    Mutation mutation(state);
    if (!mutation) return "Recursive settings write";
    std::unique_lock lock(state.properties_);
    if (state.sections_.contains(key)) return "Use a typed edit for a module settings section";
    state.current_.game.insert_or_assign(std::string(key), std::move(next));
    mutation.release(std::move(lock));
    return nullptr;
}
#endif

SettingsState::SettingsState(const Config& config, WindowRegistry& windows, Jobs& jobs, RuntimeAccess& access)
    : service{this,
        [](void* data) noexcept { return static_cast<SettingsState*>(data)->limit.load(std::memory_order_relaxed); },
        [](void* data) noexcept { return static_cast<SettingsState*>(data)->restart_.load(std::memory_order_relaxed); },
        [](void* data, SettingsOp op, std::uint32_t fps) noexcept -> const char* {
            auto& self = *static_cast<SettingsState*>(data);
            if (self.access_.stopped()) [[unlikely]] return "Runtime is shut down";
            if (op == SettingsOp::Limit) [[likely]] {
                self.limit.store(fps, std::memory_order_relaxed);
                return nullptr;
            }
            if (self.config_.settingsFile.empty()) return "No settings file configured";
            const auto action = op == SettingsOp::Save ? Request::Save : Request::Reload;
            Mutation mutation(self);
            if (!mutation) return "Recursive settings request";
            const auto pending = self.pending_.load(std::memory_order_relaxed);
            if (pending != Request::None && pending != action &&
                !(pending == Request::Edit && action == Request::Save))
                return "Conflicting settings requests in the same frame";
            self.pending_.store(action, std::memory_order_relaxed);
            return nullptr;
        },
#if ALPHA_DOCUMENT_FORMATS
        property, read, edit, readSection,
#endif
      },
      limit(config.maxFps), config_(config), windows_(windows), jobs_(jobs), access_(access) {
    current_.hotReload = config.hotReload;
    filtered_.store(config.hotReload != HotReloadSettings{}, std::memory_order_relaxed);
#ifndef ALPHA_DISABLE_HOT_RELOAD
    observed_ = stamp();
#endif
    auto& g = current_.graphics;
    g.backend = backendKey(config.graphics);
    g.width = config.width;
    g.height = config.height;
    g.fullscreen = config.fullscreen;
    g.msaaSamples = config.msaaSamples;
    setMode(g, config.presentMode);
    current_.performance = {config.workers, config.adaptive};
    jobs_.setAdaptive(config.adaptive);
#if ALPHA_DOCUMENT_FORMATS
    current_.game = config.game;
#endif
}

GameSettings SettingsState::snapshot() const {
    std::shared_lock lock(properties_);
    return snapshotLocked();
}

GameSettings SettingsState::snapshotLocked() const {
    auto result = current_;
    result.performance.adaptive = jobs_.adaptive();
    auto& g = result.graphics;
    auto mode = g.mode();
    windows_.snapshotPrimary(g.width, g.height, mode, g.fullscreen);
    setMode(g, mode);
    g.maxFps = limit.load(std::memory_order_relaxed);
    return result;
}

#if ALPHA_DOCUMENT_FORMATS
Status SettingsState::stage(Json::Object patch) {
    if (access_.stopped()) return fail("Runtime is shut down");
    if (access_.onOwner())
        if (auto status = access_.requireOwner(); !status) return status;
    RuntimeAccess::Exclusive change(access_, "Settings operation in progress");
    Mutation mutation(*this);
    if (!mutation) return fail("Recursive settings edit");
    if (pending_.load(std::memory_order_relaxed) == Request::Reload)
        return fail("Conflicting settings requests in the same frame");
    auto combined = edits_;
    mergeSettings(combined, patch);
    auto next = edited(combined);
    if (!next) return std::unexpected(std::move(next).error());
    if (auto valid = validate(*next); !valid) return std::unexpected(std::move(valid).error());
    if (auto updates = prepareChanges(*next); !updates) return std::unexpected(std::move(updates).error());
    edits_ = std::move(combined);
    if (pending_.load(std::memory_order_relaxed) == Request::None)
        pending_.store(Request::Edit, std::memory_order_relaxed);
    return {};
}
#endif

Status SettingsState::apply(GameSettings next) {
    Mutation mutation(*this);
    if (!mutation) return fail("Recursive settings write");
    return commit(std::move(next), mutation);
}

Status SettingsState::commit(GameSettings next, Mutation& mutation) {
    RuntimeAccess::Exclusive change(access_, "Settings operation in progress");
    if (auto valid = validate(next); !valid) return std::unexpected(std::move(valid).error());
#if ALPHA_DOCUMENT_FORMATS
    auto changes = prepareChanges(next);
    if (!changes) return std::unexpected(std::move(changes).error());
#endif
    std::unique_lock lock(properties_);
    auto& g = next.graphics;
    if (auto status = windows_.applyPrimary(g.width, g.height, g.mode(), g.fullscreen); !status) return status;
    limit.store(g.maxFps, std::memory_order_relaxed);
    jobs_.setAdaptive(next.performance.adaptive);
    restart_.store(g.backend != backendKey(config_.graphics) || g.msaaSamples != config_.msaaSamples ||
                   next.performance.workers != config_.workers, std::memory_order_relaxed);
    const bool policyChanged = current_.hotReload != next.hotReload;
    current_ = std::move(next);
    if (policyChanged) {
        ++policyRevision_;
        filtered_.store(current_.hotReload != HotReloadSettings{}, std::memory_order_release);
#ifndef ALPHA_DISABLE_HOT_RELOAD
        candidate_.reset();
#endif
    }
    mutation.release(std::move(lock));
#if ALPHA_DOCUMENT_FORMATS
    notify(*changes);
#endif
    return {};
}

Status SettingsState::reload() {
    if (config_.settingsFile.empty()) return fail("No settings file configured");
#ifndef ALPHA_DISABLE_HOT_RELOAD
    observed_ = stamp();
    candidate_.reset();
#endif
    auto next = loadSettings(config_.settingsFile);
    if (!next) return fail("Cannot reload settings: " + next.error());
    return apply(std::move(*next));
}

Status SettingsState::save() {
    if (config_.settingsFile.empty()) return fail("No settings file configured");
    if (auto status = saveSettings(config_.settingsFile, snapshot()); !status) return status;
#ifndef ALPHA_DISABLE_HOT_RELOAD
    observed_ = stamp();
    candidate_.reset();
#endif
    return {};
}

#ifndef ALPHA_DISABLE_HOT_RELOAD
std::optional<Stamp> SettingsState::stamp() const {
    if (!config_.watchSettings || !policy().enabled || !policy().settings || config_.settingsFile.empty()) return {};
    auto info = detail::stamp(config_.settingsFile);
    return info ? std::optional(*info) : std::nullopt;
}

Status SettingsState::poll() {
    if (!config_.watchSettings || !policy().enabled || !policy().settings || config_.settingsFile.empty()) return {};
    const auto now = std::chrono::steady_clock::now();
    if (now < nextCheck_) return {};
    nextCheck_ = now + std::chrono::milliseconds(150);
    auto modified = stamp();
    if (!modified || modified == observed_) {
        candidate_.reset();
        return {};
    }
    if (candidate_ != modified) {
        candidate_ = modified;
        return {};
    }
    return reload();
}
#endif

Status SettingsState::flush(bool success) {
    if (pending_.load(std::memory_order_relaxed) == Request::None) return {};
    Request action;
    {
        Mutation mutation(*this);
        if (!mutation) return fail("Recursive settings flush");
        action = pending_.exchange(Request::None, std::memory_order_relaxed);
#if ALPHA_DOCUMENT_FORMATS
        auto edits = std::exchange(edits_, {});
        if (success && !edits.empty()) {
            auto next = edited(edits);
            if (!next) return std::unexpected(std::move(next).error());
            if (auto status = commit(std::move(*next), mutation); !status) return status;
        }
#endif
    }
    if (!success) return {};
    if (action == Request::Save) return save();
    if (action == Request::Reload) return reload();
    return {};
}

}

Settings detail::DesktopHost::settings() const noexcept { return world_->host.settings(); }

Result<GameSettings> detail::DesktopHost::currentSettings() const {
    if (auto status = world_->requireOwner(); !status) return std::unexpected(std::move(status).error());
    return world_->settings.snapshot();
}

Status detail::DesktopHost::applySettings(GameSettings settings) {
    if (auto status = world_->requireOwner(); !status) return status;
    return world_->settings.apply(std::move(settings));
}

Status detail::DesktopHost::saveSettings() const {
    if (auto status = world_->requireOwner(); !status) return status;
    return world_->settings.save();
}

Status detail::DesktopHost::reloadSettings() {
    if (auto status = world_->requireOwner(); !status) return status;
    return world_->settings.reload();
}

}
