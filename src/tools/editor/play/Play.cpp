#include "ComponentAccess.hpp"
#include "PlayAdapter.hpp"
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

#ifdef ALPHA_PLAY_RELOAD
const char* alphaReloadKey() noexcept;
#else
static constexpr const char* alphaReloadKey() noexcept { return ""; }
#endif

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
        alphaReloadKey(), sizeof(Game), alignof(Game), Game::rebind};
    return &api;
}
