#pragma once

#include <Alpha/Engine/detail/GameSession.hpp>
#include <Alpha/Engine/detail/PackedArchive.hpp>

namespace Alpha::Engine::detail {

class PackedScene final {
    GameSession* session_;
public:
    explicit PackedScene(GameSession& session) noexcept : session_(&session) {}
    [[nodiscard]] Result<unsigned long long> revision() const {
        if (auto status = session_->access().requireOwner(); !status) return fail(status.error());
        return session_->sceneRevision;
    }
    [[nodiscard]] Result<unsigned long long> membershipRevision() const {
        if (auto status = session_->access().requireOwner(); !status) return fail(status.error());
        const auto* objects = session_->active->objects.value;
        return (session_->sceneRevision << 32) | (objects ? objects->membershipRevision() : 0u);
    }
    template<class T> bool mayHaveComponent() const noexcept {
        if constexpr (std::is_same_v<std::remove_cv_t<T>, Transform>) return true;
        if (!session_->access().requireOwner()) return true;
        return session_->scene().template has<std::remove_cv_t<T>>();
    }
    template<class... T, class F> void each(F&& fn) {
        if (!session_->access().requireOwner()) return;
        session_->scene().eachVisible<T...>([&](unsigned id) { return !session_->creations.hidden(id); },
                                              static_cast<F&&>(fn));
    }
    using CreationScope = decltype(GameSession::creations)::Scope;
    [[nodiscard]] Status withObjectRollback(void* context, Status (*run)(void*), CreationScope scope) {
        if (auto status = session_->access().requireOwner(); !status) return status;
        RuntimeAccess::Activation activation(session_->access());
        return session_->creations.run(*this, [&] { return run(context); }, scope);
    }
    [[nodiscard]] auto ownObjects(CreationScope::Storage& journal, unsigned offset) {
        return session_->creations.own(journal, offset);
    }
    [[nodiscard]] Result<GameObject*> createObject(const char* name, bool persistent = false) {
        if (auto status = session_->access().requireOwner(); !status) return fail(status.error());
        if (persistent && session_->creations.active()) return fail("Cannot persist objects during scene activation");
        auto spawn = [&] { return session_->scene().createObject(name); };
        return persistent ? spawn() : session_->creations.create(*this, spawn);
    }
#if __has_include(<string>)
    [[nodiscard]] Result<GameObject*> createObject(const std::string& name, bool persistent = false) {
        if (std::strlen(name.c_str()) != name.size()) return fail("Invalid object name");
        return createObject(name.c_str(), persistent);
    }
#endif
    GameObject* findObject(unsigned long long id) noexcept {
        if (!session_->access().requireOwner() || id > ~0u || session_->creations.hidden(id)) return nullptr;
        return session_->scene().findObject(static_cast<unsigned>(id));
    }
    [[nodiscard]] Status destroyObject(unsigned long long id) {
        if (auto status = session_->access().requireOwner(); !status) return status;
        if (id > ~0u || session_->creations.hidden(id)) return fail("Unknown object");
        return session_->scene().destroyObject(static_cast<unsigned>(id));
    }
    template<class... T> [[nodiscard]] Status registerComponents() {
        if (auto status = session_->access().requireIdle(); !status) return status;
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
#if !ALPHA_PS1 || ALPHA_SCENE_WORLD || ALPHA_GAME_WORLDS
    void relocateRuntime(void* runtime) noexcept {
        if (state_) state_->saveExtension.relocate(runtime);
    }
#endif
    ~PackedHost() { if (state_) SessionAllocator<GameSession>::release(state_); }

    [[nodiscard]] static Result<PackedHost> create(GameConfig config, const char* executable) {
        PackedHost owner(SessionAllocator<GameSession>::allocate());
        if (!owner.state_) return fail("No runtime storage available");
        auto& s = *owner.state_;
        if (!s.active) return fail("No scene storage available");
        s.onCleanupError = config.onCleanupError;
#if !ALPHA_PS1
        if (!s.onCleanupError) s.onCleanupError = [](const Status& result) noexcept {
            std::fprintf(stderr, "[AlphaEngine] Scene cleanup: %s\n", result.error().c_str());
        };
#endif
#if __has_include(<filesystem>)
        if (!config.preferences.empty()) config.settingsFile = config.preferences.c_str();
#endif
        auto status = s.device.open(config, executable);
        if (!status) return fail(status.error());
        s.width = config.width;
        s.height = config.height;
        return static_cast<PackedHost&&>(owner);
    }

    GameDevice& device() const noexcept { return state_->device; }
    PackedArchive archive() const noexcept { return PackedArchive(*state_); }
    RuntimeResources resources() const { return {state_->resources.get(), device().jobs()}; }
    [[nodiscard]] auto assetRevision() const { return resources().revision(); }
    bool shouldQuit() const noexcept { return device().shouldQuit(); }
    [[nodiscard]] Status shutdown() { return state_->stop(); }
    [[nodiscard]] Status advanceScripts(float dt, GameInput input) {
        return state_->access().frame([&] { return state_->advanceScripts(dt, input); });
    }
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
