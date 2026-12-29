#pragma once

#include "SceneBuild.hpp"
#include <Alpha/Engine/FrameClock.hpp>
#include <Alpha/Engine/Runtime.hpp>
#include <memory>
#include <functional>
#include <span>
#include <vector>

namespace Alpha::Engine::Authoring {
class DebugDraw;
template<class Layout, class Modules>
class PlaySession {
    SceneBuild<Layout> build_;
    std::filesystem::path assets_;
    Modules& modules_;
    typename Modules::Lease api_;
    std::vector<typename Modules::Lease> generationOwners_;
    std::unique_ptr<void, void (*)(void*)> game_{nullptr, [](void*) {}};
    std::string empty_;
    Alpha::Engine::FrameClock clock_;

  public:
    explicit PlaySession(Modules& modules,std::filesystem::path assets) : assets_(std::move(assets)), modules_(modules) {}
    bool paused{}, step{};
    unsigned frames{};
    bool playing() const { return bool(game_); }
    const char* name() const { return api_->scene(game_.get()); }
    int scene() const { return int(api_->index(game_.get())); }
    GameObject* object(Runtime& runtime, unsigned i) const { return api_->object(game_.get(), runtime, i); }
    const auto* spriteClip(unsigned i) const {
        const auto& level = build_.levels()[scene()];
        return i < level.count ? level.objects[i].clip : nullptr;
    }
    void view(typename Layout::View value) { api_->view(game_.get(), value); }
    Result<unsigned> reloadPanels(Runtime& runtime, std::span<const std::pair<std::string, std::string>> panels) {
        if (!playing()) return fail("No active Play session");
        if (!api_->reloadPanels) return fail("This game module does not support panel reload");
        if (auto status = runtime.jobs().waitIdle(); !status) return fail(status.error());
        return api_->reloadPanels(game_.get(), panels);
    }
    Result<unsigned> reloadSource(Runtime& runtime, std::string_view path, std::string_view source, float dt) {
        if (!playing()) return fail("No active Play session");
        if (auto status = runtime.jobs().waitIdle(); !status) return fail(status.error());
        constexpr std::string_view scripts = "src/scripts/lua/";
        if (path.starts_with(scripts))
            return runtime.reloadLuaBehaviour(path.substr(scripts.size()), source, dt);
        if (!api_->reloadUI) return fail("This game module does not support UI reload");
        return api_->reloadUI(game_.get(), runtime, path, source, dt);
    }
    Status replaceCode(Runtime& runtime, const SceneProject<Layout>& project, const typename Modules::Lease& next) {
        if (!playing()) return fail("No active Play session");
        if (!next || !next->compatible()) return fail("Incompatible game module");
        if (next == api_) return {};
        if (auto status = api_->canReplaceWith(*next); !status) return status;
        if (auto status = project.validate(next->validate); !status) return status;
        if (auto status = runtime.jobs().waitIdle(); !status) return status;
        generationOwners_.push_back(std::move(api_));
        api_ = next;
        api_->rebind(game_.get());
        clock_.tick(true);
        return {};
    }
    Status initialize(Runtime& runtime) {
        auto empty = runtime.serializeGame();
        if (!empty)
            return fail(empty.error());
        empty_ = std::move(*empty);
        return {};
    }
    Status play(Runtime& runtime, const SceneProject<Layout>& project, unsigned first) {
        if (playing())
            return fail("Already playing");
        auto api = modules_.acquire();
        if (!api) return fail(api.error());
        return play(runtime, project, first, std::move(*api));
    }
    Status play(Runtime& runtime, const SceneProject<Layout>& project, unsigned first, typename Modules::Lease api) {
        if (playing()) return fail("Already playing");
        if (!api || !api->compatible()) return fail("Incompatible game module");
        if (first >= project.scenes.size()) return fail("Invalid start scene");
        if (auto result = project.validate(api->validate); !result)
            return result;
        if (auto status = build_.prepare(project, assets_); !status) return status;
        const auto& levels = build_.levels();
        paused = step = false;
        frames = 0;
        decltype(game_) instance{api->create(levels.data(), unsigned(levels.size()), first), api->destroy};
        if (!instance)
            return fail("Cannot create game instance");
        if (auto status = runtime.beginGameScope(); !status) return status;
        api_ = std::move(api);
        game_ = std::move(instance);
        auto started = runtime.clearLuaBehaviourSources(true);
        if (started) started = api_->start(game_.get(), runtime);
        if (!started) {
            if (auto cleanup = stop(runtime); !cleanup) return cleanup;
        }
        return started;
    }
    Status stop(Runtime& runtime) {
        if (!playing()) return {};
        if (auto status = runtime.jobs().waitIdle(); !status) return status;
        if (auto status = runtime.deserializeGame(empty_); !status) return status;
        game_.reset();
        auto cleared = runtime.clearLuaBehaviourSources();
        if (auto status = runtime.endGameScope(); !status) return status;
        api_.reset();
        generationOwners_.clear();
        return cleared;
    }
    void systems(auto& out) const {
        if (playing() && api_->systems) api_->systems(game_.get(), out);
        else out.clear();
    }
    bool enableSystem(unsigned index, bool enabled) {
        return playing() && api_->enableSystem && api_->enableSystem(game_.get(), index, enabled);
    }
    Status tick(Runtime& runtime, DebugDraw* overlay = nullptr, const std::function<void()>& fallback = {}) {
        if (!playing())
            return runtime.tick(0.f, false);
        float dt = clock_.tick(!frames || paused);
        if constexpr (requires { api_->debugFrame; }) {
            if (overlay && api_->debugFrame) {
                const bool hold = paused && !step;
                step = false;
                if (!hold) ++frames;
                return api_->debugFrame(game_.get(), runtime, dt, hold, *overlay, fallback);
            }
        }
        if (paused && !step) {
            if (auto result = api_->paint(game_.get(), runtime); !result)
                return result;
            return runtime.tick(0.f, false);
        }
        step = false;
        ++frames;
        return api_->frame(game_.get(), runtime, dt);
    }
};
}
