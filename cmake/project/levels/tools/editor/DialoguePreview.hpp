#pragma once
#include "PlayApi.hpp"
#include "ScriptInspector.hpp"
namespace Editor {
class DialoguePreview {
    const PlayApi* api_{};
  public:
    void bind(const PlayApi* api) { api_ = api; }
    std::filesystem::path source() const { return api_ && api_->source ? api_->source() : std::filesystem::path{}; }
    bool editing(const ScriptInspector& inspector) const {
        return inspector.active && inspector.document().path.filename().string().ends_with(".ui.json");
    }
    bool toolbar(const ScriptInspector& inspector, Surface& controls, Box area) {
        return api_ && api_->preview && inspector.active &&
               api_->preview(inspector.document().path,inspector.document().text,controls,area,nullptr);
    }
    void draw(const ScriptInspector& inspector, Surface& controls, Runtime& runtime, Box view) {
        if (api_ && api_->preview) api_->preview(inspector.document().path,inspector.document().text,controls,view,&runtime);
    }
};
}
