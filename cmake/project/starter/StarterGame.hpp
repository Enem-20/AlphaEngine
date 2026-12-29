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

#include <Alpha/Engine/GameHud.hpp>
#if ALPHA_GAME_SCENES && (ALPHA_SCENE_FIXED_HZ || ALPHA_PLAY_MODULE)
#include <Alpha/Engine/Simulation.hpp>
#endif

namespace Gameplay {

struct StarterGame {
    [[no_unique_address]] Alpha::Engine::UI::DefaultHud hud;
#if ALPHA_GAME_SCENES
    Scenes scenes;
    StarterSchedule<GameSystems> controls;
#if ALPHA_SCENE_FIXED_HZ || ALPHA_PLAY_MODULE
    struct Commands {
        LevelInputSystem::Resource frame;
#if ALPHA_GAME_DIALOGUE
        Alpha::Engine::UI::DialogueInput dialogue;
#endif
        void mergeInput(const Commands& next) {
            frame.mergeInput(next.frame);
#if ALPHA_GAME_DIALOGUE
            dialogue.mergeInput(next.dialogue);
#endif
        }
        void consumeEdges() {
            frame.consumeEdges();
#if ALPHA_GAME_DIALOGUE
            dialogue.consumeEdges();
#endif
        }
    };
    Commands sampled;
    Alpha::Engine::Game::SceneSimulation<Commands> fixed;
    auto& simulation() noexcept { return fixed; }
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
        if (auto result = controls.paint(runtime, scenes); !result) return result;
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
#if ALPHA_GAME_SCENES && (ALPHA_SCENE_FIXED_HZ || ALPHA_PLAY_MODULE)
        fixed.reset();
#endif
        if (auto result = hud.start(runtime); !result) return result;
#if ALPHA_GAME_DIALOGUE
        auto face = DialogueAssets::font();
        if (!face || !DialogueAssets::load(dialogue) || !panel.load(DialogueAssets::layout))
            return Alpha::Engine::fail("Invalid dialogue assets");
        font = std::move(*face);
#endif
#if ALPHA_GAME_SCENES
        return controls.start(runtime, scenes);
#else
        return {};
#endif
    }

#if ALPHA_GAME_SCENES && (ALPHA_SCENE_FIXED_HZ || ALPHA_PLAY_MODULE)
    Alpha::Engine::Status advanceSimulation(Alpha::Engine::Runtime& runtime, float dt) {
        if (!fixed.replay.playing()) {
#if ALPHA_GAME_DIALOGUE
            sampled.dialogue = Alpha::Engine::UI::DialogueInput::read(runtime);
#if ALPHA_GAMEPAD && !ALPHA_PS1
            sampled.dialogue.applyPad(controls.samplePrimaryPad());
#endif
#endif
            if (auto result = controls.read(runtime, scenes, sampled.frame); !result) return result;
        }
        auto update = [&](float step, const Commands& commands) -> Alpha::Engine::Status {
#if ALPHA_GAME_DIALOGUE
            const bool active = dialogue.active();
            const auto& input = commands.dialogue;
            panel.update(dialogue, input, input.use, viewport(runtime), step);
            if (active || dialogue.active()) return {};
#endif
            return controls.update(runtime, scenes, step,
                                   [&](unsigned port) { return commands.frame.read(port); });
        };
        return fixed.advance(runtime, scenes, dt, [&]() -> const Commands& { return sampled; },
                             update, [](auto&) {});
    }
#endif
    Alpha::Engine::Status frame(Alpha::Engine::Runtime& runtime, float dt) {
#if ALPHA_PLAY_MODULE
        return frameWithOverlay(runtime, dt, [] {});
    }
    Alpha::Engine::Status frameWithOverlay(Alpha::Engine::Runtime& runtime, float dt, auto&& overlay) {
#endif
#if ALPHA_GAME_SCENES || ALPHA_GAME_DIALOGUE
        auto render = [&] {
            auto status = paint(runtime);
#if ALPHA_PLAY_MODULE
            if (status) overlay();
#endif
            return status;
        };
#endif
#if ALPHA_GAME_SCENES && (ALPHA_SCENE_FIXED_HZ || ALPHA_PLAY_MODULE)
#if !ALPHA_SCENE_FIXED_HZ
        if (fixed.replay.recording() || fixed.replay.playing())
#endif
        {
            if (auto result = advanceSimulation(runtime, dt); !result) return result;
            if (auto result = hud.update(runtime, dt, scenes); !result) return result;
            return runtime.tick(dt, false, [&] {
                fixed.prepare(runtime, scenes);
                return render();
            });
        }
#endif
#if !ALPHA_GAME_SCENES || !ALPHA_SCENE_FIXED_HZ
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
            return runtime.tick(dt, true, render);
#endif
#if ALPHA_GAME_SCENES
        if (auto result = controls.update(runtime, scenes, dt); !result)
            return result;
        if (auto result = hud.update(runtime, dt, scenes); !result) return result;
#else
        if (auto result = hud.update(runtime, dt, nullptr); !result) return result;
#endif
#if ALPHA_GAME_SCENES
        return runtime.tick(dt,true,[&]{
            scenes.sync(runtime);
            return render();
        });
#else
        return runtime.tick(dt);
#endif
#endif
    }
};

}
