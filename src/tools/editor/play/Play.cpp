#include "PlayApi.hpp"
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
        [](std::vector<Editor::ComponentSource>& types) {
            Gameplay::Layout::componentTypes([&]<class T>(const char* name) {
                auto& entry = types.emplace_back();
                entry.value.type = name;
                T defaults{};
                Gameplay::Layout::properties(defaults, [&](const char* key, auto value) {
                    using Value = decltype(value);
                    using Limits = std::numeric_limits<Value>;
                    entry.value.fields.push_back({key, double(value)});
                    double upper = double((Limits::max)());
                    if constexpr (std::is_integral_v<Value> && sizeof(Value) >= 8)
                        upper = std::nextafter(upper, 0.);
                    entry.numbers.push_back({key, double(Limits::lowest()), upper, std::is_integral_v<Value>});
                });
                auto choice = [&](const char* field, double value, const char* label) {
                    entry.choices.push_back({field, label, value});
                };
                if constexpr (requires { T::editorChoices(choice); }) T::editorChoices(choice);
#if ALPHA_HAS_STATIC_REFLECTION
                constexpr auto location = std::meta::source_location_of(^^T);
                entry.path = std::filesystem::path(location.file_name()).lexically_proximate(ALPHA_PROJECT_ROOT).generic_string();
                entry.line = location.line();
#else
                entry.path = "src/components/SceneComponents.hpp";
#endif
            });
        },
        [](const Editor::PlayApi::Component& component) {
            return Gameplay::Layout::configure(component, nullptr);
        },
        [](Alpha::Engine::GameObject* live, const Editor::PlayApi::Component& component,
           const Gameplay::Layout::Property& property) {
            auto value = property.value;
            if (live)
                Gameplay::Layout::componentTypes([&]<class T>(const char* name) {
                    if (component.type != name)
                        return;
                    if (auto* state = live->getComponent<T>())
                        Gameplay::Layout::properties(*state, [&](const char* key, auto data) {
                            if (property.name == key)
                                value = double(data);
                        });
                });
            return value;
        },
        [](Alpha::Engine::GameObject* live, const Editor::PlayApi::Component& component,
           const Gameplay::Layout::Property& property) {
            bool changed = false;
            if (live)
                Gameplay::Layout::componentTypes([&]<class T>(const char* name) {
                    if (component.type != name) return;
                    if (auto* state = live->getComponent<T>())
                        Gameplay::Layout::properties(*state, [&](const char* key, auto& data) {
                            if (property.name == key)
                                changed = Gameplay::Layout::assign(data, property.value);
                        });
                });
            return changed;
        },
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
