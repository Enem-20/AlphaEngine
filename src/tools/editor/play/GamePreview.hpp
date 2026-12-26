#pragma once

#include <Alpha/Engine/DialogueView.hpp>
#include <Alpha/Engine/PanelLayout.hpp>
#include <optional>
#if ALPHA_GAME_DIALOGUE
#include <GameDialogue.hpp>
#endif

#if defined(ALPHA_EDITOR_PANEL_PREVIEW)
#include ALPHA_EDITOR_PANEL_PREVIEW
#endif

namespace Editor {
class GamePreview {
#if defined(ALPHA_EDITOR_PANEL_PREVIEW)
    PanelPreview panel_;
#endif
    UI::DialogueView preview_;
    Dialogue sample_;
    UI::BitmapFont dialogFont_, defaultFont_;
    std::string previous_;
    std::filesystem::path path_;
    bool valid_{}, dialogue_{};

  public:
    static std::filesystem::path dialogueSource() {
#if ALPHA_GAME_DIALOGUE
        return std::filesystem::path(ALPHA_PROJECT_ROOT) / "assets" / Gameplay::DialogueAssets::layoutPath;
#else
        return {};
#endif
    }
    static std::filesystem::path source() {
#if defined(ALPHA_EDITOR_PANEL_PREVIEW)
        return std::filesystem::path(ALPHA_PROJECT_ROOT) / "assets" / PanelPreview::path;
#else
        return dialogueSource();
#endif
    }
    bool toolbar(const auto& inspector, Surface& controls, Box area) {
#if defined(ALPHA_EDITOR_PANEL_PREVIEW)
        if (inspector.active && inspector.document().path == source()) {
            panel_.toolbar(controls, area);
            return true;
        }
#endif
        return false;
    }
    bool editing(const auto& inspector) const {
        return inspector.active && inspector.document().path.filename().string().ends_with(".ui.json");
    }
    void draw(const auto& inspector, Surface& controls, Runtime& runtime, Box view, PreviewContext* context) {
        const auto& doc = inspector.document();
        if (path_ != doc.path || previous_ != doc.text) {
            path_ = doc.path;
            previous_ = doc.text;
            dialogue_ = path_ == dialogueSource();
            valid_ = false;
#if defined(ALPHA_EDITOR_PANEL_PREVIEW)
            if (path_ == source())
                valid_ = panel_.load(doc.text);
            else
#endif
#if ALPHA_GAME_DIALOGUE
            if (dialogue_) {
                using namespace Gameplay::DialogueAssets;
                if (!sample_.active() && load(sample_)) {
                    sample_.start();
                    for (unsigned i = 0; i < preview && sample_.active(); ++i)
                        sample_.advance();
                }
                if (dialogFont_.texture.empty())
                    if (auto face = font())
                        dialogFont_ = std::move(*face);
                valid_ = sample_.active() && preview_.load(doc.text);
            } else
#endif
            {
                if (defaultFont_.texture.empty()) {
                    auto file = readDocumentFile(std::filesystem::path(ALPHA_EDITOR_BUILD) /
                                                 "bin/assets/ui/FiraSans.fnt");
                    if (file)
                        if (auto face = UI::BitmapFont::parse("ui/FiraSans.fnt", *file))
                            defaultFont_ = std::move(*face);
                }
                valid_ = preview_.layout.load(doc.text);
            }
        }
        if (!valid_) {
            controls.text({view.x + 8, view.y + 8, view.w, 23}, "Invalid UI layout or dialogue", 0xff9988);
            return;
        }
#if defined(ALPHA_EDITOR_PANEL_PREVIEW)
        if (path_ == source()) {
            std::optional<UI::PanelTrace> trace;
            if (context) trace.emplace(*context);
            if (!panel_.draw(controls, runtime, view))
                controls.text({view.x + 8, view.y + 8, view.w, 23}, "Panel draw failed", 0xff9988);
            return;
        }
#endif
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
            preview_.draw(canvas, sample_);
            if (context && sample_.active()) {
                const auto& roles = preview_.roles;
                auto record = [&](const auto& key, auto rect) { (*context)(key, rect, preview_.scale); };
                record(roles.panel, preview_.panel);
                record(roles.name, preview_.name);
                record(roles.words, preview_.words);
                if (preview_.options.empty()) record(roles.next, preview_.next);
                else record(roles.replies, preview_.replies);
                for (auto option : preview_.options) {
                    record(roles.item, option);
                    record(roles.caption, preview_.layout[roles.caption].resolve(option, preview_.scale));
                }
            }
        } else
            canvas.draw(preview_.layout);
        if (!canvas.ok)
            controls.text({view.x + 8, view.y + 8, view.w, 23}, "UI draw failed", 0xff9988);
    }
};
}
