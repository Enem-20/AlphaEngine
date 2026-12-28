#pragma once

#include "OriginSession.hpp"
#include "SceneEditing.hpp"

namespace Editor {
class OriginStage {
    OriginSession session_;
    std::string pendingError_;
    std::uint64_t failedDraft_{}, failedProject_{};

  public:
    SceneEditing objects;
    const std::string& name = session_.name;
    explicit OriginStage(Surface& ui) : objects(session_.document, ui, 0) {}
    Status open(Document& project, const std::string& asset) {
        auto status = session_.open(project, asset);
        objects.edits.hiddenId = session_.cameraId;
        return status;
    }
    Scene& scene() { return session_.document.edit.scene(); }
    Status insert(const std::string& asset) {
        if (dragging() || blocked()) return fail("Finish the current Origin edit first");
        auto status = session_.insert(asset);
        objects.edits.hiddenId = session_.cameraId;
        return status;
    }
    bool dragging() const { return objects.dragging(); }
    Status undo(bool redo) {
        if (dragging()) return fail("Finish the current edit first");
        auto status = session_.undo(redo);
        objects.edits.hiddenId = session_.cameraId;
        return status;
    }
    bool blocked() const { return !pendingError_.empty(); }
    Status sync(Document& project, bool replace = false) {
        if (dragging()) return {};
        if (!replace && blocked() && failedDraft_ == session_.document.revision() && failedProject_ == project.revision())
            return {};
        auto status = session_.sync(replace);
        if (!status) {
            pendingError_ = status.error();
            failedDraft_ = session_.document.revision();
            failedProject_ = project.revision();
        } else
            pendingError_.clear();
        objects.edits.hiddenId = session_.cameraId;
        return status;
    }
    void resolve(Surface& ui, Document& project, int x, int w) {
        if (ui.button({x, 103, w, 25}, "Apply my draft", true, session_.pending()))
            (void)sync(project, true);
        else if (ui.button({x, 134, w, 24}, "Discard draft and reload")) {
            if (auto s = session_.discard(); s) {
                pendingError_.clear();
                objects.edits.hiddenId = session_.cameraId;
            } else
                pendingError_ = s.error();
        }
        ui.text({x, 165, w, 23}, pendingError_, Palette::error);
    }
};
}
