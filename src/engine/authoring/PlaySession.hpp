#pragma once

#include "SceneBuild.hpp"
#include "SimulationTimeline.hpp"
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
    std::filesystem::path assets_, generated_;
    Modules& modules_;
    typename Modules::Lease api_;
    std::vector<typename Modules::Lease> generationOwners_;
    SimulationTimeline timeline_;
    std::unique_ptr<void, void (*)(void*)> game_{nullptr, [](void*) {}};
    unsigned first_{};
    typename Layout::View view_{};
    bool hasView_{};
    PlayRate rate_;
    std::string empty_;
    Alpha::Engine::FrameClock clock_;

    Status restart(Runtime& runtime, unsigned seed) {
        const auto& levels = build_.levels();
        decltype(game_) next{api_->create(levels.data(), unsigned(levels.size()), first_), api_->destroy};
        if (!next) return fail("Cannot restart game instance");
        if (auto status = runtime.jobs().waitIdle(); !status) return status;
        if (auto status = runtime.deserializeGame(empty_); !status) return status;
        game_ = std::move(next);
        if (api_->simulation.seed) api_->simulation.seed(game_.get(), seed);
        if (auto status = api_->start(game_.get(), runtime); !status) return status;
        if (hasView_) api_->view(game_.get(), view_);
        frames = 0;
        return {};
    }

  public:
    explicit PlaySession(Modules& modules, std::filesystem::path assets, std::filesystem::path generated = {})
        : assets_(std::move(assets)), generated_(std::move(generated)), modules_(modules) {}
    bool paused{}, step{};
    unsigned frames{};
    static constexpr auto speeds = PlayRate::speeds;
    static constexpr auto speedLabels = PlayRate::labels;
    unsigned speedIndex() const { return rate_.index(); }
    float speed() const { return rate_.value(); }
    bool setSpeed(unsigned index) { return rate_.select(index); }
    bool playing() const { return bool(game_); }
    const char* name() const { return api_->scene(game_.get()); }
    int scene() const { return int(api_->index(game_.get())); }
    GameObject* object(Runtime& runtime, unsigned i) const { return api_->object(game_.get(), runtime, i); }
    const auto* spriteClip(unsigned i) const {
        const auto& level = build_.levels()[scene()];
        return i < level.count ? level.objects[i].clip : nullptr;
    }
    void view(typename Layout::View value) {
        view_ = value;
        hasView_ = true;
        api_->view(game_.get(), value);
    }
    SimulationInfo simulation() const { return playing() ? timeline_.info(api_->simulation, game_.get()) : SimulationInfo{}; }
    Status recordSimulation(Runtime&, unsigned seed = 1) { return timeline_.record(simulation(), seed); }
    Status saveSimulation(const std::filesystem::path& file) const {
        if (!playing()) return fail("Start Play before saving a replay");
        return timeline_.save(api_->simulation, game_.get(), file, build_.levels()[first_].name);
    }
    Status loadSimulation(const std::filesystem::path& file) {
        if (!playing()) return fail("Start Play before loading a replay");
        return timeline_.load(api_->simulation, game_.get(), file, build_.levels()[first_].name);
    }
    Status replaySimulation(Runtime&) { return timeline_.replay(simulation()); }
    Status seekSimulation(Runtime&, unsigned tick) { return timeline_.seek(simulation(), tick); }
    Status endSimulation() {
        if (playing()) timeline_.clear(api_->simulation, game_.get());
        step = false;
        return {};
    }
    void npcRoutes(const auto& visit) const {
        if (playing() && api_->routes) api_->routes(game_.get(), visit);
    }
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
        if (auto status = build_.validateAdditions(next->validate); !status) return status;
        if (auto status = runtime.jobs().waitIdle(); !status) return status;
        if (timeline_.active()) return fail("End simulation recording or replay before reloading C++");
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
        if (auto status = build_.prepare(project, assets_, generated_, api->validate); !status) return status;
        const auto& levels = build_.levels();
        paused = step = false;
        first_ = first;
        hasView_ = false;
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
        timeline_.clear(api_->simulation, game_.get());
        game_.reset();
        rate_ = {};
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
        const bool debugging = timeline_.active();
        if (debugging) {
            if (auto s = timeline_.prepare(api_->simulation, game_, runtime, paused, step,
                                           [&](unsigned seed) { return restart(runtime, seed); }); !s) return s;
            if (simulation().atEnd()) { paused = true; step = false; }
        }
        const auto elapsed = clock_.tick(!frames || paused);
        const float dt = rate_.delta(elapsed, paused, step, paused && step ? simulation().hz : 0u);
        auto result = present(runtime, dt, overlay, fallback);
        // Return to the editable workspace only after releasing all borrows.
        if constexpr (requires { api_->graphTrace().takePause(); }) {
            if (api_->graphTrace) {
                auto&& trace = api_->graphTrace();
                // Exclude the live inspector wait from the next simulation delta.
                if constexpr (requires { trace.takeWait(); })
                    if (trace.takeWait()) clock_.tick(true);
                if (trace.takePause()) {
                    paused = true;
                    step = false;
                }
            }
        }
        if (debugging) {
            const auto info = simulation();
            if (info.atEnd()) paused = true;
            if (!result && info.mismatch) return present(runtime, 0.f, overlay, fallback);
        }
        return result;
    }
private:
    Status present(Runtime& runtime, float dt, DebugDraw* overlay, const std::function<void()>& fallback) {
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
