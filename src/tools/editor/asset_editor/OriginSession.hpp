#pragma once
#include "Origin.hpp"

namespace Editor {
class OriginSession {
    Document* project_{};
    std::uint64_t revision_{}, projectRevision_{};
    using Asset = Authoring::Origin<LevelFormat>;
    std::string baseline_;
    Status reload() {
        auto file = project_->origin(name);
        if (!file) return fail(file.error());
        auto decoded = Asset::decode(*file, validator(project_->catalog));
        if (!decoded) return fail(decoded.error());
        baseline_ = std::move(*file);
        auto& edit = document.edit;
        auto id = edit.object() ? edit.object()->id : 0;
        document.catalog = project_->catalog;
        document.store();
        auto& scene = edit.scene();
        scene = std::move(*decoded);
        cameraId = -1;
        if (scene.objects.front().spatial() && !scene.spatial()) {
            scene.append({"Preview camera", "Camera", 0, 0, 60, 100, "#ffffff", 500});
            cameraId = scene.objects.back().id;
        }
        int index = std::max(0, scene.indexOf(id));
        if (scene.objects[index].id == cameraId) index = 0;
        edit.select({index}, index);
        revision_ = document.revision();
        projectRevision_ = project_->revision();
        return {};
    }

  public:
    Document document{{}, true};
    std::string name;
    int cameraId{-1};
    Status open(Document& projectDoc, const std::string& asset) {
        project_ = &projectDoc;
        name = asset;
        return reload();
    }
    bool pending() const { return revision_ != document.revision(); }
    Status discard() { return reload(); }
    Status undo(bool redo) {
        if (pending()) return fail("Resolve the pending Origin edit before Undo");
        project_->undo(redo);
        return reload();
    }
    Status sync(bool replace = false) {
        document.catalog = project_->catalog;
        if (revision_ == document.revision())
            return projectRevision_ == project_->revision() ? Status{} : reload();
        if (projectRevision_ != project_->revision()) {
            auto current = project_->origin(name);
            if (!current) return fail(current.error());
            if (!replace && *current != baseline_) return fail("Origin changed during editing. Local draft retained.");
        }
        auto capture = Asset::capture(document.edit.scene(), 0);
        auto result = capture ? Origin::update(*project_, name, *capture) : Status(fail(capture.error()));
        if (!result) return result;
        baseline_ = project_->edit.origins.at(name);
        revision_ = document.revision();
        projectRevision_ = project_->revision();
        return {};
    }
};
}
