#pragma once

#include <Alpha/Engine/DialogueView.hpp>
#include <Alpha/Engine/PanelLayout.hpp>
#include "PreviewRegistry.hpp"
#include <optional>
#include <utility>
#if ALPHA_GAME_DIALOGUE
#include <GameDialogue.hpp>
#endif

#if defined(ALPHA_EDITOR_PANEL_PREVIEWS)
#include ALPHA_EDITOR_PANEL_PREVIEWS
#elif defined(ALPHA_EDITOR_PANEL_PREVIEW)
#include ALPHA_EDITOR_PANEL_PREVIEW
#endif

#if !defined(ALPHA_EDITOR_PANEL_PREVIEWS)
namespace Editor {
#if defined(ALPHA_EDITOR_PANEL_PREVIEW)
using PanelPreviews = PreviewRegistry<PanelPreview>;
#else
using PanelPreviews = PreviewRegistry<>;
#endif
}
#endif

namespace Editor {
class GamePreview {
    PanelPreviews panels_{ALPHA_PROJECT_ROOT};
    PreviewPath dialoguePath_{dialogueSource()};
    static void configure(auto& panel, PreviewContext& context) {
        if constexpr (requires {
                          panel.describe(context);
                          panel.activate(context.requested);
                          panel.state();
                      }) {
            if (context.states.empty()) panel.describe(context);
            if (std::exchange(context.autoSelect, false)) {
                if constexpr (requires { panel.statesFor(context); }) panel.statesFor(context);
                for (auto& description : context.descriptions)
                    if (description.name == context.focus && description.state != panel.state() &&
                        std::ranges::find(context.states, panel.state()) == context.states.end()) {
                        context.requested = description.state;
                        break;
                    }
            }
            if (!context.requested.empty()) {
                panel.activate(context.requested);
                context.requested.clear();
            }
            context.active = panel.state();
        }
    }
    UI::DialogueView preview_;
    Dialogue sample_;
    UI::BitmapFont dialogFont_, defaultFont_;
    std::string previous_;
    std::filesystem::path path_;
    bool valid_{}, dialogue_{};

    bool load(const std::string& text) {
        bool loaded{};
        if (panels_.visit(path_, [&](auto& panel) { loaded = panel.load(text); })) return loaded;
#if ALPHA_GAME_DIALOGUE
        if (dialogue_) {
            using namespace Gameplay::DialogueAssets;
            if (!sample_.active() && Gameplay::DialogueAssets::load(sample_)) {
                sample_.start();
                for (unsigned i = 0; i < preview && sample_.active(); ++i)
                    sample_.advance();
            }
            if (dialogFont_.texture.empty())
                if (auto face = font()) dialogFont_ = std::move(*face);
            return sample_.active() && preview_.load(text);
        }
#endif
        if (defaultFont_.texture.empty()) {
            auto file = readDocumentFile(std::filesystem::path(ALPHA_EDITOR_BUILD) / "bin/assets/ui/FiraSans.fnt");
            if (file)
                if (auto face = UI::BitmapFont::parse("ui/FiraSans.fnt", *file)) defaultFont_ = std::move(*face);
        }
        return preview_.layout.load(text);
    }

  public:
    static std::filesystem::path dialogueSource() {
#if ALPHA_GAME_DIALOGUE
        return std::filesystem::path(ALPHA_PROJECT_ROOT) / "assets" / Gameplay::DialogueAssets::layoutPath;
#else
        return {};
#endif
    }
    static std::filesystem::path source() {
        auto first = PanelPreviews(ALPHA_PROJECT_ROOT).first();
        return first.empty() ? dialogueSource() : first;
    }
    bool supports(const std::filesystem::path& path) const {
        return panels_.contains(path) || dialoguePath_.matches(path);
    }
    bool toolbar(const auto& inspector, Surface& controls, Box area) {
        if (!inspector.active) return false;
        bool shown{};
        panels_.visit(inspector.document().path, [&](auto& panel) {
            if constexpr (requires { panel.toolbar(controls, area); }) {
                panel.toolbar(controls, area);
                shown = true;
            }
        });
        return shown;
    }
    bool editing(const auto& inspector) const {
        return inspector.active && inspector.document().path.filename().string().ends_with(".ui.json");
    }
    void draw(const auto& inspector, Surface& controls, Runtime& runtime, Box view, PreviewContext* context) {
        const auto& doc = inspector.document();
        if (path_ != doc.path || previous_ != doc.text) {
            path_ = doc.path;
            previous_ = doc.text;
            dialogue_ = dialoguePath_.matches(path_);
            valid_ = load(doc.text);
        }
        if (!valid_) {
            controls.text({view.x + 8, view.y + 8, view.w, 23}, "Invalid UI layout or dialogue", Palette::error);
            return;
        }
        if (panels_.visit(path_, [&](auto& panel) {
            std::optional<UI::PanelTrace> trace;
            if (context) {
                configure(panel, *context);
                trace.emplace(*context, !context->focus.empty());
            }
            if (!panel.draw(controls, runtime, view))
                controls.text({view.x + 8, view.y + 8, view.w, 23}, "Panel draw failed", Palette::error);
        })) return;
        UI::WidgetCanvas canvas(runtime.draw(), {view.x, view.y, view.w, view.h},
                                dialogue_ ? dialogFont_ : defaultFont_);
        if (dialogue_) {
            if (context && context->interactive) {
                UI::DialogueInput input;
                input.x = controls.mouse.x;
                input.y = controls.mouse.y;
                input.hover = controls.hover(view);
                input.click = controls.click(view);
                input.downMouse = controls.mouse.down;
                input.release = controls.mouse.released;
                preview_.update(sample_, input, true, canvas.area, context->dt);
            }
            std::optional<UI::PanelTrace> trace;
            if (context) trace.emplace(*context, !context->focus.empty());
            preview_.draw(canvas, sample_);
            if (context && sample_.active()) {
                const auto& roles = preview_.roles;
                if (context->descriptions.empty()) {
                    for (auto& key : {roles.name, roles.words, roles.caption})
                        context->descriptions.push_back({std::string(key), "Label", {}});
                    for (auto& key : {roles.item, roles.next})
                        context->descriptions.push_back({std::string(key), "Button", {}});
                }
            }
        } else
            canvas.draw(preview_.layout);
        if (!canvas.ok) controls.text({view.x + 8, view.y + 8, view.w, 23}, "UI draw failed", Palette::error);
    }
};
}
