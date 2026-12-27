#pragma once

#include "StageStack.hpp"
#include "MaterialStage.hpp"
#include "WidgetStage.hpp"
#include "OriginStage.hpp"
#include "Origin.hpp"
#include "DialoguePreview.hpp"
#include "ScriptInspector.hpp"
#include "ShaderWatch.hpp"

namespace Editor {

template<class Open, class Attach, class Insert, class Close, class Inspect>
struct StageActions {
    Open open;
    Attach attach;
    Insert insert;
    Close close;
    Inspect inspect;
};

struct StageInspector {
    Surface& ui;
    int x, width;
};

struct StageViewport {
    Runtime& runtime;
    Surface& ui;
    Box region, view;
    bool& styled;
    bool close{};
};

inline Status changeStageText(ScriptInspector& script, bool redo, auto apply) {
    script.undo(redo);
    auto status = apply(script.document().text);
    if (!status) script.undo(!redo);
    return status;
}

struct MaterialEditor {
    struct Inspector { const ScriptInspector& script; };
    struct Viewport { PreviewTiles& tiles; ShaderWatch& shaders; bool building; };
    MaterialStage stage;
    static constexpr bool sceneNavigation = false, usesTiles = true;

    static bool accepts(const std::filesystem::path& path, const std::filesystem::path& assets) {
        return path.extension() == ".mat" && path.parent_path() != assets / "materials/sprites";
    }
    const auto& path() const { return stage.path; }
    bool cancel() { return stage.field.cancel(); }
    Status reload(const std::string& text) { return stage.change(text); }
    Status history(ScriptInspector& script, bool redo) {
        return changeStageText(script, redo, [&](const auto& text) { return reload(text); });
    }
    void hierarchy(Surface& ui, int width, int bottom, const std::vector<std::string>& sources) {
        stage.hierarchy(ui, width, bottom, sources);
    }
    void inspect(StageInspector panel, Inspector context, auto& actions) {
        auto file = stage.inspector(panel.ui, panel.x, panel.width, context.script.modified(path()));
        if (!file.empty()) actions.open(std::move(file));
    }
    Status draw(StageViewport& frame, Viewport context) {
        frame.styled = true;
        return stage.draw(frame.runtime, frame.ui, frame.region, context.tiles, context.building, frame.close,
                          [&] { context.shaders.request(); });
    }
};

struct WidgetEditor {
    struct Inspector { Document& document; bool canAttach; };
    struct Viewport { DialoguePreview& dialogue; float dt; bool available; };
    WidgetStage stage;
    static constexpr bool sceneNavigation = false, usesTiles = false;

    const auto& path() const { return stage.source().path; }
    bool cancel() { return stage.cancel(); }
    Status reload(const std::string& text) { return stage.change(text, false); }
    Status history(ScriptInspector& script, bool redo) {
        return changeStageText(script, redo, [&](const auto& text) { return reload(text); });
    }
    void hierarchy(Surface& ui, int width, int bottom) {
        stage.hierarchy(ui, width, bottom);
    }
    void inspect(StageInspector panel, Inspector context, auto& actions) {
        if (stage.inspector(panel.ui, panel.x, panel.width)) {
            actions.open(path());
            return;
        }
        auto* owner = context.document.edit.object();
        if (!owner || !context.canAttach || panel.ui.height <= 480) return;
        const auto type = stage.componentType();
        if (type.empty()) return;
        if (ComponentAttachment::check(context.document, *owner, {type, {}}) != ComponentAttachment::Check::Available)
            return;
        if (panel.ui.button({panel.x, panel.ui.height - 62, panel.width, 25}, "Attach to " + owner->name))
            actions.attach(type);
    }
    Status draw(StageViewport& frame, Viewport preview) {
        frame.styled = true;
        const bool available = preview.available;
        auto result = stage.draw(
            frame.ui, frame.runtime.draw(), frame.region, frame.view, preview.dt,
            [&](const char*) { return available; }, frame.close,
            [&](const auto& path, const auto& code, Box view, Box bar, PreviewContext& context) {
                return available && preview.dialogue.stage(path, code, frame.ui, frame.runtime, view, bar, context);
            });
        if (!result) frame.close = true;
        return result;
    }
};

struct OriginEditor {
    struct Inspector { Document& document; ComponentInspector& components; };
    struct Viewport { PreviewTiles& tiles; Navigation& navigation; const DocumentSession& sources; bool refresh; };
    OriginStage stage;
    static constexpr bool sceneNavigation = true, usesTiles = false;

    explicit OriginEditor(Surface& ui) : stage(ui) {}
    bool blocked() const { return stage.blocked(); }
    bool cancel() { return stage.field.cancel(); }
    Status history(ScriptInspector&, bool redo) {
        stage.undo(redo);
        return {};
    }
    void hierarchy(Surface& ui, int width, int bottom) {
        stage.hierarchy(ui, width, bottom);
    }
    void inspect(StageInspector panel, Inspector context, auto& actions) {
        auto& ui = panel.ui;
        const int x = panel.x, w = panel.width;
        ui.text({x, 44, w, 24}, "Origin / edits apply to all", 0x93c5f5);
        ui.text({x, 72, w, 24}, stage.name);
        if (blocked()) stage.resolve(ui, context.document, x, w);
        else if (ui.button({x, 103, w, 25}, "Add to scene", true))
            actions.insert(Origin::insert(context.document, stage.name));
        else if (ui.button({x, 134, w, 24}, "Back to scene"))
            actions.close();
        else stage.inspector(ui, x, w, actions.inspect, &context.components);
    }
    Status draw(StageViewport& frame, Viewport context, auto sprite, auto material) {
        auto result = stage.draw(frame.runtime, frame.ui, frame.region, frame.view, context.navigation, context.tiles,
                                 frame.styled, sprite, material, context.sources, context.refresh, frame.close);
        if (!result) frame.close = true;
        return result;
    }
};

using AssetStages = StageStack<MaterialEditor, WidgetEditor, OriginEditor>;
}
