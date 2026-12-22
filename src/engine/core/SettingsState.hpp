#pragma once

#include <Alpha/Engine/Runtime.hpp>
#include "graphics/WindowRegistry.hpp"
#include "modules/Library.hpp"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <thread>
#include <map>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <vector>

namespace Alpha::Engine::detail {

class SettingsState {
public:
    SettingsState(const Config&, WindowRegistry&, Jobs&, RuntimeAccess&);
    const SettingsService service;
    std::atomic_uint32_t limit;
    GameSettings snapshot() const;
    const HotReloadSettings& policy() const { return current_.hotReload; }
    std::uint64_t policyRevision() const { return policyRevision_; }
    bool resourceEnabled(std::string_view path) const {
        if (!filtered_.load(std::memory_order_acquire)) return true;
        std::shared_lock lock(properties_);
        return current_.hotReload.resourceEnabled(path);
    }
    Status apply(GameSettings);
    Status reload();
    Status save();
#ifndef ALPHA_DISABLE_HOT_RELOAD
    Status poll();
#endif
    Status flush(bool commit);
#if ALPHA_DOCUMENT_FORMATS
    Status replace(std::span<const SettingsSection> previous, std::span<const SettingsSection> next, void* state);
    void disconnect();
#endif
private:
    const Config& config_;
    WindowRegistry& windows_;
    Jobs& jobs_;
    RuntimeAccess& access_;
    // Serialize writers, but only lock the readable snapshot when publishing it.
    // Module hooks may read settings. A recursive write must fail, not wait for itself.
    mutable std::shared_mutex properties_;
    std::condition_variable_any ready_;
    std::thread::id writer_;
    bool notifying_{};
    class Mutation {
        SettingsState* state_;
    public:
        explicit Mutation(SettingsState&);
        Mutation(const Mutation&) = delete;
        ~Mutation();
        void release(std::unique_lock<std::shared_mutex> lock);
        explicit operator bool() const { return state_ != nullptr; }
    };
    GameSettings current_;
    std::atomic_bool filtered_{};
    std::uint64_t policyRevision_{};
    std::atomic_bool restart_{};
    enum class Request { None, Edit, Save, Reload };
    std::atomic<Request> pending_{};
#ifndef ALPHA_DISABLE_HOT_RELOAD
    std::optional<Stamp> observed_, candidate_;
    std::chrono::steady_clock::time_point nextCheck_{};
    std::optional<Stamp> stamp() const;
#endif
    GameSettings snapshotLocked() const;
    Status commit(GameSettings, Mutation&);
#if ALPHA_DOCUMENT_FORMATS
    static const char* property(void*, const char*, std::size_t, const NativeValue&, CopySetting, void*) noexcept;
    static bool read(void*, SettingText, void*) noexcept;
    static bool readSection(void*, const char*, std::size_t, SettingText, void*) noexcept;
    static bool edit(void*, const char*, std::size_t, SettingText, void*) noexcept;
    struct Section {
        const SettingsSection* api;
        void* state;
    };
    struct Update {
        Section section;
        std::unique_ptr<void, void (*)(void*) noexcept> value;
        void notify() const noexcept {
            if (section.api->notify) section.api->notify(section.state, value.get());
        }
    };
    std::map<std::string, Section, std::less<>> sections_;
    void notify(std::vector<Update>&);
    Json::Object edits_;
    static Result<Update> prepare(Section section, Json::Object& game);
    Result<std::vector<Update>> prepareChanges(GameSettings& next) const;
    Result<GameSettings> edited(const Json::Object& patch) const;
    Status stage(Json::Object patch);
    static void mergeSettings(Json::Object&, const Json::Object&);
#endif
};

}
