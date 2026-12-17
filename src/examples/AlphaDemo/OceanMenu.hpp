#pragma once

#include <Alpha/Engine/Game.hpp>
#include <Alpha/Engine/Panel.hpp>
#include <Alpha/Engine/Screen.hpp>
#include <array>
#include <cstdio>

namespace Demo {
using namespace Alpha::Engine;

struct OceanMenu {
    struct Scheme { const char* name; Vec3 colors[3]; };
    static constexpr Scheme schemes[]{
        {"Лагуна", {{.008f,.055f,.18f}, {.006f,.34f,.52f}, {.14f,.94f,.85f}}},
        {"Сирень", {{.055f,.009f,.14f}, {.38f,.12f,.68f}, {.98f,.50f,.96f}}},
        {"Закат", {{.15f,.019f,.045f}, {.75f,.14f,.04f}, {1.f,.72f,.27f}}}
    };
    static constexpr std::array weights{.135f, .078f, .036f};

#if ALPHA_UI_DOCUMENTS
    struct Controls {
        float height;
        unsigned palette;
        std::string_view title;
        bool paused{};
        std::string_view pauseTitle{"Пауза"};

        void nextColor() {
            palette = (palette + 1) % std::size(schemes);
            title = schemes[palette].name;
        }
        void togglePause() {
            paused = !paused;
            pauseTitle = paused ? "Продолжить" : "Пауза";
        }
    };
    UI::Screen<Controls> panel;
#else
    UI::View panel;
#endif
    UI::View hud;
    unsigned palette{};
    float amplitude{.75f};
    bool paused{};

    static std::string heightLabel(float value) {
        return "Высота волн    " + std::to_string(std::lround(value * 100)) + " %";
    }

    static Result<OceanMenu> create(Runtime& runtime, const Material& water) {
        unsigned color = 0;
        float value = .75f;
        for (const auto& param : water.parameters) {
            if (param.name == "weights" && !param.rows.empty())
                value = std::clamp(.75f * param.rows.front() / weights[0], 0.f, 1.f);
            if (param.name == "palette" && !param.rows.empty())
                for (unsigned i = 0; i < std::size(schemes); ++i)
                    if (param.rows.front() == schemes[i].colors[0].x) color = i;
        }
        using enum UI::Anchor;
        constexpr UI::Canvas canvas{.referenceWidth=1280, .referenceHeight=720};
#if ALPHA_UI_DOCUMENTS
        auto menu = UI::load(runtime, "ui/ocean.json", Controls{value, color, schemes[color].name});
#else
        constexpr UI::Button primary{.normal=0x107576ff, .highlight=0x0c9895ff, .active=0x055359ff};
        constexpr UI::Button secondary{.normal=0x213b50ff, .highlight=0x345b79ff, .active=0x102535ff};
        auto menu = UI::Panel({.anchor=Left, .x=40, .width=322, .padding=26, .gap=12,
                               .background=0x081928f1, .canvas=canvas})
            .text({"ПАЛИТРА ОКЕАНА", 14, 0x64dfcbff, "left"})
            .text({schemes[color].name, 38, 0xffffffff, "left"}, "title")
            .button("Сменить цвет", "color", primary)
            .text({heightLabel(value), 17, 0xc9dce9ff, "left"}, "value")
            .slider("height", value)
            .button("Пауза", "pause", secondary)
            .text({"Tab   Выбор      Enter   Применить", 14, 0xa4bdcfff})
            .build(runtime);
#endif
        if (!menu) return std::unexpected(std::move(menu).error());
        auto hud = UI::Panel({.anchor=TopRight, .x=-28, .y=28, .width=134, .padding=12,
                              .background=0x081928dc, .canvas=canvas})
            .text({"Океан", 17, 0x7cf6dfff}, "fps")
            .build(runtime);
        if (!hud) {
            (void)menu->destroy();
            return std::unexpected(std::move(hud).error());
        }
#if ALPHA_HAS_STATIC_REFLECTION
        if constexpr (Game::hasLua) {
            auto behaviour = hud->object("fps")->addBehaviour("Lua", "hud.lua");
            if (!behaviour) {
                (void)hud->destroy();
                (void)menu->destroy();
                return std::unexpected(std::move(behaviour).error());
            }
        }
#endif
        return OceanMenu{std::move(*menu), std::move(*hud), color, value};
    }

    Status update(Material& water) {
#if ALPHA_UI_DOCUMENTS
        if (auto status = panel.update(); !status)
            std::fprintf(stderr, "UI: %s\n", status.error().c_str());
        paused = panel.model.paused;
        const float value = panel.model.height;
        const unsigned color = panel.model.palette;
#else
        if (panel.clicked("pause")) {
            paused = !paused;
            if (auto s = panel.setText("pause", paused ? "Продолжить" : "Пауза"); !s) return s;
        }
        const auto* height = panel.get<UI::Slider>("height");
        const float value = height ? height->value : amplitude;
        const unsigned color = panel.clicked("color") ? (palette + 1) % std::size(schemes) : palette;
#endif
        if (color != palette) {
            palette = color;
            for (int i = 0; i < 3; ++i) {
                const auto c = schemes[palette].colors[i];
                if (auto set = water.setRow("palette", i + 1, c.x, c.y, c.z); !set) return set;
            }
#if !ALPHA_UI_DOCUMENTS
            if (auto s = panel.setText("title", schemes[palette].name); !s) return s;
#endif
        }
        if (value != amplitude) {
            amplitude = value;
            for (int i = 0; i < 3; ++i) {
                if (auto set = water.setRow("weights", i + 1, weights[i] * amplitude / .75f); !set) return set;
            }
#if !ALPHA_UI_DOCUMENTS
            return panel.setText("value", heightLabel(amplitude));
#endif
        }
        return {};
    }
};
}
