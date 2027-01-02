#include "ComponentAccess.hpp"
#include "PlayAdapter.hpp"
#include "PlayDebug.hpp"
#include "ProjectDevices.hpp"
#include <Alpha/Engine/Authoring/SimulationBinding.hpp>
#include <Scenes.hpp>
#include "Game.hpp"
#include "Surface.hpp"
#include "GamePreview.hpp"
#ifdef ALPHA_EDITOR_EXTENSIONS
#include ALPHA_EDITOR_EXTENSIONS
static_assert(AlphaEditorExtensions::extensions.valid(), "Invalid editor extension descriptors");
#endif
#ifdef ALPHA_EDITOR_COMPONENT_FILTER
#include ALPHA_EDITOR_COMPONENT_FILTER
#endif

#ifdef ALPHA_EDITOR_DEBUG_DRAW
#include ALPHA_EDITOR_DEBUG_DRAW
#endif

template<class Adapter>
static Alpha::Engine::Status debugFrame(void* data, Alpha::Engine::Runtime& runtime, float dt, bool hold,
                                         Alpha::Engine::Authoring::DebugDraw& draw,
                                         const std::function<void()>& fallback) {
    Alpha::Engine::UI::LivePanels::Scope scope(Adapter::panels(data));
    Alpha::Engine::PlayerRouting::Scope routes(Adapter::devices(data).get());
    auto& game = Adapter::debugGame(data);
    auto paint = [&] {
#ifdef ALPHA_EDITOR_DEBUG_DRAW
        // Project overlays may change the projection. Draw engine NPC routes
        // in camera space first, without duplicating project collider outlines.
        if (fallback) draw.withLayers(Alpha::Engine::Authoring::DebugDraw::Paths, fallback);
        AlphaEditorDebug::draw(game, runtime, draw);
#else
        if (fallback) fallback();
#endif
    };
    if (hold) {
        if (auto status = Adapter::paint(data, runtime); !status) return status;
        paint();
        return runtime.tick(0.f, false);
    }
    if constexpr (requires { game.frameWithOverlay(runtime, dt, paint); })
        return game.frameWithOverlay(runtime, dt, paint);
    paint();
    return Adapter::frame(data, runtime, dt);
}

#if defined(_WIN32)
#define ALPHA_PLAY_EXPORT __declspec(dllexport)
#else
#define ALPHA_PLAY_EXPORT __attribute__((visibility("default")))
#endif

#ifdef ALPHA_EDITOR_SAVES
#include <Alpha/Engine/Authoring/SaveInspector.hpp>
#include ALPHA_EDITOR_SAVES
extern "C" ALPHA_PLAY_EXPORT Alpha::Engine::Authoring::ProjectSaveCodec alphaSaveInspector1() {
    return &AlphaEditorSaves::edit;
}
#endif

#ifdef ALPHA_EDITOR_LAYOUT
#include ALPHA_EDITOR_LAYOUT
extern "C" ALPHA_PLAY_EXPORT void alphaEditorLayout(Alpha::Json::Value& document) {
    document = AlphaEditorLayout::document();
}
#endif

#ifdef ALPHA_PLAY_RELOAD
const char* alphaReloadKey() noexcept;
#else
static constexpr const char* alphaReloadKey() noexcept { return ""; }
#endif

extern "C" ALPHA_PLAY_EXPORT const Editor::ProjectNetwork* alphaProjectNetwork() {
    static constexpr auto network = Editor::projectNetworkBinding<Editor::PlayAdapter<Gameplay::Game>>(
        []([[maybe_unused]] const char* scene) -> std::span<const unsigned> {
#if ALPHA_WORLD_OBJECTS
            if (scene) return Gameplay::Worlds::members(scene);
#endif
            return {};
        });
    return &network;
}

extern "C" ALPHA_PLAY_EXPORT const Editor::PlayApi* alphaPlay() {
    using Game = Editor::PlayAdapter<Gameplay::Game>;
    static const Editor::PlayApi api{
        Editor::PlayApi::revision,
        Editor::describeComponents,
        Editor::validateComponent,
        Editor::readProperty,
        Editor::writeProperty,
        Game::create, Game::destroy, Game::start, Game::frame,
        Game::scene, Game::index, Game::object, Game::view, Game::paint,
        []([[maybe_unused]] const Editor::PlayApi::Component& entry,
           [[maybe_unused]] const std::vector<Editor::PlayApi::Component>& entries) {
#ifdef ALPHA_EDITOR_COMPONENT_FILTER
            return Editor::allowComponent(entry, entries);
#else
            return true;
#endif
        },
        Editor::GamePreview::source,
        [](const std::filesystem::path& path, const std::string& text, Editor::Surface& ui,
           Editor::Box area, Alpha::Engine::Runtime* runtime, Editor::PreviewContext* context) {
            static Editor::GamePreview view;
            struct Preview {
                const std::filesystem::path& path;
                const std::string& text;
                bool active{true};
                const Preview& document() const { return *this; }
            } doc{path,text};
            if (!runtime) return view.toolbar(doc,ui,area);
            if (context && !view.supports(path)) return false;
            view.draw(doc, ui, *runtime, area, context);
            return true;
        }, Editor::readTextProperty,
#ifdef ALPHA_EDITOR_EXTENSIONS
        &AlphaEditorExtensions::extensions,
#else
        nullptr,
#endif
        alphaReloadKey(), sizeof(Game), alignof(Game), Game::rebind,
        Editor::PlayDebug<Game>::systems, Editor::PlayDebug<Game>::enableSystem,
        debugFrame<Game>,
#ifdef ALPHA_EDITOR_DEBUG_DRAW
        true,
#else
        false,
#endif
        Alpha::Engine::BehaviorTrace::recorder, Game::reloadUI, Game::reloadPanels,
        Alpha::Engine::Authoring::simulationBinding<Game>(), Editor::PlayDebug<Game>::routes,
        Editor::describeReferences
    };
    return &api;
}
