#pragma once
#include "PlayApi.hpp"
#include "ScriptInspector.hpp"
#include "StyleAssets.hpp"
#include <chrono>
namespace Editor {
class DialoguePreview {
    const PlayApi* api_{};
    std::string source_, resolved_;
    std::chrono::steady_clock::time_point check_{};
    const std::string& resolve(const ScriptInspector& inspector) {
        const auto& text = inspector.document().text;
        if (!text.contains("$style")) return text;
        const auto now = std::chrono::steady_clock::now();
        if (text != source_ || now >= check_) {
            check_ = now + std::chrono::milliseconds(500);
            StyleAssets assets;
            assets.configure(inspector.sources());
            assets.scan(project.root / "assets");
            auto data = assets.resolve(text);
            source_ = text;
            resolved_ = data ? std::move(data->layout) : std::string{};
        }
        return resolved_.empty() ? text : resolved_;
    }
  public:
    void bind(const PlayApi* api) { api_ = api; }
    std::filesystem::path source() const { return api_ && api_->source ? api_->source() : std::filesystem::path{}; }
    bool stage(const std::filesystem::path& path, const std::string& code, Surface& controls, Runtime& runtime,
               Box view, Box toolbar, PreviewContext& context) {
        if (!api_ || !api_->preview) return false;
        if (toolbar.w >= 180) api_->preview(path, code, controls, toolbar, nullptr, &context);
        auto mouse = controls.mouse;
        auto gestures = controls.gestures;
        if (!context.interactive) {
            controls.mouse = {};
            controls.gestures = {};
        }
        bool drawn = api_->preview(path, code, controls, view, &runtime, &context);
        controls.mouse = mouse;
        controls.gestures = std::move(gestures);
        return drawn;
    }
    bool editing(const ScriptInspector& inspector) const {
        return inspector.active && inspector.document().path.filename().string().ends_with(".ui.json");
    }
    bool toolbar(const ScriptInspector& inspector, Surface& controls, Box area) {
        return api_ && api_->preview && inspector.active &&
               api_->preview(inspector.document().path,inspector.document().text,controls,area,nullptr,nullptr);
    }
    void draw(const ScriptInspector& inspector, Surface& controls, Runtime& runtime, Box view) {
        if (api_ && api_->preview) api_->preview(inspector.document().path,resolve(inspector),controls,view,&runtime,nullptr);
    }
};
}
