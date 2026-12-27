#include "ComponentAccess.hpp"
#include <Scenes.hpp>
#include "Game.hpp"
#include "Surface.hpp"
#include "GamePreview.hpp"
#ifdef ALPHA_EDITOR_COMPONENT_FILTER
#include ALPHA_EDITOR_COMPONENT_FILTER
#endif

#if defined(_WIN32)
#define ALPHA_PLAY_EXPORT __declspec(dllexport)
#else
#define ALPHA_PLAY_EXPORT __attribute__((visibility("default")))
#endif

#ifdef ALPHA_EDITOR_LAYOUT
#include ALPHA_EDITOR_LAYOUT
extern "C" ALPHA_PLAY_EXPORT void alphaEditorLayout(Alpha::Json::Value& document) {
    document = AlphaEditorLayout::document();
}
#endif

extern "C" ALPHA_PLAY_EXPORT const Editor::PlayApi* alphaPlay() {
    using Game = Gameplay::Game;
    static const Editor::PlayApi api{
        Editor::PlayApi::revision,
        Editor::describeComponents,
        Editor::validateComponent,
        Editor::readProperty,
        Editor::writeProperty,
        [](const Gameplay::Layout::Level* levels, unsigned count, unsigned first) -> void* {
            auto* game = new (std::nothrow) Game;
            if (game)
                game->scenes.source(levels, count, first);
            return game;
        },
        [](void* p) { delete static_cast<Game*>(p); },
        [](void* p, Alpha::Engine::Runtime& runtime) { return static_cast<Game*>(p)->start(runtime); },
        [](void* p, Alpha::Engine::Runtime& runtime, float dt) {
            return static_cast<Game*>(p)->frame(runtime, dt);
        },
        [](void* p) { return static_cast<Game*>(p)->scenes.name(); },
        [](void* p) { return static_cast<Game*>(p)->scenes.index(); },
        [](void* p, Alpha::Engine::Runtime& runtime, unsigned i) {
            return static_cast<Game*>(p)->scenes.object(runtime, i);
        },
        [](void* p, Gameplay::Layout::View v) { static_cast<Game*>(p)->scenes.view = v; },
        [](void* p, Alpha::Engine::Runtime& runtime) { return [](auto& game, auto& target) {
            if constexpr (requires { game.paint(target); })
                return game.paint(target);
            else
                return game.scenes.draw(target);
        }(*static_cast<Game*>(p), runtime); },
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
            if (context && path != view.source() && path != view.dialogueSource()) return false;
            view.draw(doc, ui, *runtime, area, context);
            return true;
        }};
    return &api;
}
