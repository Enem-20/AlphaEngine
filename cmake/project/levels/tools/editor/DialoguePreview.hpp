#pragma once

#include <Alpha/Engine/DialogueView.hpp>
#if ALPHA_GAME_DIALOGUE
#include <GameDialogue.hpp>
#endif

#if defined(ALPHA_EDITOR_PANEL_PREVIEW)
#include ALPHA_EDITOR_PANEL_PREVIEW
#endif

namespace Editor {
class DialoguePreview {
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
    bool toolbar(const ScriptInspector& inspector, Surface& controls, Box area) {
#if defined(ALPHA_EDITOR_PANEL_PREVIEW)
        if (inspector.active && inspector.document().path == source()) {
            panel_.toolbar(controls, area);
            return true;
        }
#endif
        return false;
    }
    bool editing(const ScriptInspector& inspector) const {
        return inspector.active && inspector.document().path.filename().string().ends_with(".ui.json");
    }
    void draw(const ScriptInspector& inspector, Surface& controls, Runtime& runtime, Box view) {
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
            if (!panel_.draw(controls, runtime, view))
                controls.text({view.x + 8, view.y + 8, view.w, 23}, "Panel draw failed", 0xff9988);
            return;
        }
#endif
        UI::WidgetCanvas canvas(runtime.draw(), {view.x, view.y, view.w, view.h},
                                dialogue_ ? dialogFont_ : defaultFont_);
        if (dialogue_)
            preview_.draw(canvas, sample_);
        else
            canvas.draw(preview_.layout);
        if (!canvas.ok)
            controls.text({view.x + 8, view.y + 8, view.w, 23}, "UI draw failed", 0xff9988);
    }
};
}
