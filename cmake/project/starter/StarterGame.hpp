#pragma once

#include <Alpha/Engine/Game.hpp>
#if ALPHA_GAME_SCENES
#include <LevelControls.hpp>
#include <GameSystems.hpp>
#endif

#if ALPHA_GAME_DIALOGUE
#include <Alpha/Engine/DialogueView.hpp>
#include <GameDialogue.hpp>
#if ALPHA_GAMEPAD && !ALPHA_PS1 && !ALPHA_GAME_SCENES
#include <Alpha/Engine/Gamepad.hpp>
#endif
#endif

#if ALPHA_SCREEN || (defined(ALPHA_SCREEN_PATH) && __has_include(<Alpha/Engine/LuaUI.hpp>))
#include <Alpha/Engine/LuaUI.hpp>
#include <optional>
#if ALPHA_EDITOR
#include <Alpha/Engine/SaveFile.hpp>
#endif
#define ALPHA_USE_SCREEN 1
#endif

namespace Gameplay {
#if ALPHA_SCREEN
#include <Hud.inc>
#endif

struct StarterGame {
#if ALPHA_USE_SCREEN
    std::optional<Alpha::Engine::UI::LuaScreen> screen;
    Alpha::Engine::Status startScreen(Alpha::Engine::Runtime& runtime) {
#if ALPHA_EDITOR
        std::error_code ec;
        if (!std::filesystem::exists(ALPHA_SCREEN_PATH, ec) && !ec)
            return {};
        auto source = Alpha::Engine::readDocumentFile(ALPHA_SCREEN_PATH);
        if (!source)
            return Alpha::Engine::fail(source.error());
        return screen.emplace(runtime.ui()).open(source->data(), unsigned(source->size()));
#else
        return screen.emplace(runtime.ui()).open(hud);
#endif
    }
#endif
#if ALPHA_GAME_SCENES
    Scenes scenes;
    [[no_unique_address]] LevelControls controls;
#if ALPHA_SCENE_SYSTEMS
    struct Input {
        Alpha::Engine::GameInput read(Alpha::Engine::Runtime& runtime) { return runtime.input(0); }
    };
    static_assert(GameSystems::valid<Scenes, Input>);
    GameSystems::Pipeline systems;
#endif
#endif

#if ALPHA_GAME_DIALOGUE
    Alpha::Engine::Dialogue dialogue;
#if ALPHA_GAMEPAD && !ALPHA_PS1 && !ALPHA_GAME_SCENES
    Alpha::Engine::Gamepad dialoguePad;
#endif
    Alpha::Engine::UI::DialogueView panel;
    Alpha::Engine::UI::BitmapFont font;
    Alpha::Engine::UI::WidgetArea viewport(Alpha::Engine::Runtime& runtime) const {
#if ALPHA_GAME_SCENES && (ALPHA_EDITOR || ALPHA_PS1)
        auto v = scenes.view;
        return {v.x, v.y, int(v.width), int(v.height)};
#else
        if (auto window = runtime.windows().main()) {
            if (auto mouse = window->pointer(); mouse && mouse->drawableWidth > 0 && mouse->drawableHeight > 0)
                return {0, 0, mouse->drawableWidth, mouse->drawableHeight};
            return {0, 0, int(window->width().value_or(320)), int(window->height().value_or(240))};
        }
        return {0, 0, 320, 240};
#endif
    }
#endif

    Alpha::Engine::Status paint([[maybe_unused]] Alpha::Engine::Runtime& runtime) {
#if ALPHA_GAME_SCENES
#if !ALPHA_EDITOR
        if (auto result = scenes.fitCanvas(runtime); !result)
            return result;
#endif
        if (auto result = scenes.draw(runtime); !result)
            return result;
#if ALPHA_SCENE_SYSTEMS
        if (auto result = systems.sync(runtime, scenes); !result) return result;
        if (auto result = systems.draw(runtime, scenes); !result) return result;
#endif
#endif
#if ALPHA_GAME_DIALOGUE
        if (dialogue.active()) {
            Alpha::Engine::UI::WidgetCanvas canvas(runtime.draw(), viewport(runtime), font);
            panel.draw(canvas, dialogue);
            if (!canvas.ok) return Alpha::Engine::fail("Dialogue draw failed");
        }
#endif
        return {};
    }

    Alpha::Engine::Status start([[maybe_unused]] Alpha::Engine::Runtime& runtime) {
#if ALPHA_USE_SCREEN
        if (auto result = startScreen(runtime); !result)
            return result;
#endif
#if ALPHA_GAME_DIALOGUE
        auto face = DialogueAssets::font();
        if (!face || !DialogueAssets::load(dialogue) || !panel.load(DialogueAssets::layout))
            return Alpha::Engine::fail("Invalid dialogue assets");
        font = std::move(*face);
#endif
#if ALPHA_GAME_SCENES
        if (auto result = scenes.start(runtime); !result) return result;
#if ALPHA_SCENE_SYSTEMS
        systems.reset();
        return systems.sync(runtime, scenes);
#else
        return {};
#endif
#else
        return {};
#endif
    }

    Alpha::Engine::Status frame(Alpha::Engine::Runtime& runtime, float dt) {
#if ALPHA_GAME_DIALOGUE
        auto input = Alpha::Engine::UI::DialogueInput::read(runtime);
#if ALPHA_GAMEPAD && !ALPHA_PS1
#if ALPHA_GAME_SCENES
        input.applyPad(controls.samplePrimaryPad());
#else
        input.applyPad(dialoguePad.read().buttons);
#endif
#endif
        bool active = dialogue.active();
        panel.update(dialogue, input, input.use, viewport(runtime), dt);
        if (active || dialogue.active())
            return runtime.tick(dt, true, [&] { return paint(runtime); });
#endif
#if ALPHA_GAME_SCENES
        if (auto result = scenes.updateSystems(runtime, dt); !result)
            return result;
        if (auto result = controls.update(runtime, scenes, dt); !result)
            return result;
#if ALPHA_SCENE_SYSTEMS
        if (auto result = systems.sync(runtime, scenes); !result) return result;
        if (auto result = systems.update(runtime, scenes, dt, Input{}.read(runtime)); !result) return result;
#endif
#endif
#if ALPHA_USE_SCREEN
#if ALPHA_EDITOR
        if (screen)
            runtime.ui().setViewport(
                {scenes.view.x, scenes.view.y, int(scenes.view.width), int(scenes.view.height)});
#endif
        if (screen) {
            if (auto result = screen->update(dt); !result)
                return result;
        }
#endif
#if ALPHA_GAME_SCENES
        return runtime.tick(dt,true,[&]{
            scenes.sync(runtime);
            return paint(runtime);
        });
#else
        return runtime.tick(dt);
#endif
    }
};

}
