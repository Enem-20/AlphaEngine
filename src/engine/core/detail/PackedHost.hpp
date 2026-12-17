#pragma once

#include <Alpha/Engine/detail/GameSession.hpp>
#include <Alpha/Engine/detail/PackedArchive.hpp>

namespace Alpha::Engine::detail {

class PackedScene final {
    GameSession* session_;
public:
    explicit PackedScene(GameSession& session) noexcept : session_(&session) {}
    template<class... T, class F> void each(F&& fn) {
        if (session_->stopped) return;
        session_->scene().template each<T...>(static_cast<F&&>(fn));
    }
    [[nodiscard]] Result<GameObject*> createObject(const char* name) {
        if (session_->stopped) return fail("Runtime is shut down");
        return session_->scene().createObject(name);
    }
#if __has_include(<string>)
    [[nodiscard]] Result<GameObject*> createObject(const std::string& name) {
        if (std::strlen(name.c_str()) != name.size()) return fail("Invalid object name");
        return createObject(name.c_str());
    }
#endif
    GameObject* findObject(unsigned long long id) noexcept {
        return session_->stopped || id > ~0u ? nullptr : session_->scene().findObject(static_cast<unsigned>(id));
    }
    [[nodiscard]] Status destroyObject(unsigned long long id) {
        if (session_->stopped || id > ~0u) return fail("Unknown object");
        return session_->scene().destroyObject(static_cast<unsigned>(id));
    }
    template<class... T> [[nodiscard]] Status registerComponents() {
        if (session_->stopped || session_->ticking) return fail("Register components between ticks");
        auto unique = [](const detail::SceneType& type) {
            for (auto* entry = detail::SceneType::catalog; entry; entry = entry->next)
                if (entry != &type && entry->key == type.key) return false;
            return true;
        };
        if (!(unique(detail::ScenePool<T>::descriptor) && ...)) return fail("Duplicate component identifier");
        return {};
    }

};

class PackedHost final {
    GameSession* state_;
    explicit PackedHost(GameSession* state) noexcept : state_(state) {}

public:
    using Configuration = GameConfig;
    using ObjectId = unsigned long long;
#if __has_include(<string>)
    using SettingsData = GamePreferences;
#else
    struct SettingsData;
#endif
    PackedHost(const PackedHost&) = delete;
    PackedHost(PackedHost&& other) noexcept : state_(other.state_) { other.state_ = nullptr; }
    ~PackedHost() { if (state_) state_->release(); }

    [[nodiscard]] static Result<PackedHost> create(GameConfig config, const char* executable) {
        PackedHost owner(GameSession::allocate());
        if (!owner.state_) return fail("No runtime storage available");
        auto& s = *owner.state_;
#if __has_include(<filesystem>)
        if (!config.preferences.empty()) config.settingsFile = config.preferences.c_str();
#endif
        auto status = s.device.open(config, executable);
        if (!status) return fail(status.error());
        auto capabilities = s.device.capabilities();
        if (!capabilities) return fail(capabilities.error());
        s.nativeGeometry = capabilities->programmableShaders;
        s.width = config.width;
        s.height = config.height;
        return static_cast<PackedHost&&>(owner);
    }

    GameDevice& device() const noexcept { return state_->device; }
    PackedArchive archive() const noexcept { return PackedArchive(*state_); }
    RuntimeResources resources() const { return {state_->resources.get(), device().jobs()}; }
    bool shouldQuit() const noexcept { return state_->stopped || device().shouldQuit(); }
    [[nodiscard]] Status shutdown() { return state_->stop(); }
    [[nodiscard]] Status tick(float dt) { return tick(dt, true, [] {}); }
    template<class F> [[nodiscard]] Status tick(float dt, bool simulate, F&& afterUpdate) {
        return state_->tick(dt, simulate, static_cast<F&&>(afterUpdate));
    }

    [[nodiscard]] Status tick(float dt, const RenderFrame& frame) {
        return state_->tick(dt, true, [] {}, &frame);
    }

    PackedScene scene() const noexcept { return PackedScene(*state_); }

    auto& presentation() noexcept { return state_->layers; }
};
}
