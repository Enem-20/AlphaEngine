#pragma once

#include <Alpha/Engine/Authoring/AssetPaths.hpp>
#include "StageStack.hpp"
#include "MaterialStage.hpp"
#include "StyleStage.hpp"
#include "SplineStage.hpp"
#include "WidgetStage.hpp"
#include "OriginStage.hpp"
#include "Origin.hpp"
#include "DialoguePreview.hpp"
#include "ScriptInspector.hpp"
#include "ShaderWatch.hpp"

namespace Editor {

template<class Open, class Attach,class Graph>
struct StageActions {
    Open open;
    Attach attach;
    Graph graph;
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

struct SplineEditor {
    struct Inspector { const ScriptInspector& script; };
    struct Viewport {
        SceneController& controller;
        Document& document;
        PreviewTiles& tiles;
        std::function_ref<const Material*(std::string_view)> material;
    };
    SplineStage stage;
    static constexpr bool sceneNavigation = true, usesTiles = true;
    static bool accepts(const std::filesystem::path& path, const std::filesystem::path& assets) {
        auto key=path.lexically_relative(assets).generic_string();
        return Alpha::Engine::Authoring::splineSource(key);
    }
    const auto& path() const { return stage.path; }
    bool cancel() { return stage.cancel(); }
    Status reload(const std::string& text) { return stage.change(text); }
    Status history(ScriptInspector& script, bool redo) {
        return changeStageText(script, redo, [&](const auto& text) { return reload(text); });
    }
    void hierarchy(Surface& ui, int width, int bottom) { stage.hierarchy(ui,width,bottom); }
    void inspect(StageInspector panel, Inspector context, auto& actions) {
        if (stage.inspector(panel.ui,panel.x,panel.width,context.script.modified(path()),context.script.editable()))
            actions.open(path());
    }
    Status draw(StageViewport& frame, Viewport context) { return stage.draw(frame,context); }
};

struct StyleEditor {
    struct Inspector { const ScriptInspector& script; };
    struct Viewport {};
    StyleStage stage;
    static constexpr bool sceneNavigation = false, usesTiles = false;
    static bool accepts(const std::filesystem::path& path, const std::filesystem::path& assets) {
        return StyleAssets::accepts(path, assets);
    }
    const auto& path() const { return stage.path; }
    bool cancel() { return stage.field.cancel(); }
    Status reload(const std::string& text) { return stage.change(text); }
    Status history(ScriptInspector& script, bool redo) {
        return changeStageText(script, redo, [&](const auto& text) { return reload(text); });
    }
    void hierarchy(Surface& ui, int width, int bottom) { stage.hierarchy(ui, width, bottom); }
    void inspect(StageInspector panel, Inspector context, auto& actions) {
        if (stage.inspector(panel.ui, panel.x, panel.width, context.script.modified(path()))) actions.open(path());
    }
    Status draw(StageViewport& frame, Viewport) {
        frame.styled = true;
        stage.preview(frame.ui, frame.region, frame.close);
        return {};
    }
};

struct MaterialEditor {
    struct Inspector { const ScriptInspector& script; };
    struct Viewport { PreviewTiles& tiles; ShaderWatch& shaders; bool building; };
    MaterialStage stage;
    static constexpr bool sceneNavigation = false, usesTiles = true;

    static bool accepts(const std::filesystem::path& path, const std::filesystem::path& assets) {
        return path.extension() == ".mat" && !path.lexically_relative(assets).generic_string().starts_with("materials/sprites/");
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
        auto file = stage.inspector(panel.ui, panel.x, panel.width, context.script.modified(path()),actions.graph);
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
        auto* owner = context.document.edit.object();
        auto type = owner && context.canAttach && panel.ui.height > 480 ? stage.componentType() : std::string{};
        const bool attach = !type.empty() &&
            ComponentAttachment::check(context.document, *owner, {type, {}}) == ComponentAttachment::Check::Available;
        if (stage.inspector(panel.ui, panel.x, panel.width, attach ? 68 : 26)) {
            actions.open(path());
            return;
        }
        if (attach && panel.ui.button({panel.x, panel.ui.height - 62, panel.width, 25}, "Attach to " + owner->name))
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
    OriginStage stage;
    static constexpr bool sceneNavigation = true, usesTiles = false;
    explicit OriginEditor(Surface& ui) : stage(ui) {}
    bool blocked() const { return stage.blocked(); }
    bool cancel() { return false; }
    Status history(ScriptInspector&, bool redo) { return stage.undo(redo); }
};

using AssetStages = StageStack<SplineEditor, StyleEditor, MaterialEditor, WidgetEditor, OriginEditor>;
}
