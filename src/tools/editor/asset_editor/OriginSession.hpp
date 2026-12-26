#pragma once
#include "Origin.hpp"

namespace Editor {
class OriginSession {
    Document* project_{};
    std::uint64_t revision_{}, projectRevision_{};
    using Asset = Authoring::Origin<LevelFormat>;
    Status reload() {
        auto file = project_->origin(name);
        if (!file) return fail(file.error());
        auto decoded = Asset::decode(*file, validator(project_->catalog));
        if (!decoded) return fail(decoded.error());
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
    Status undo(bool redo) {
        project_->undo(redo);
        return reload();
    }
    Status sync() {
        if (projectRevision_ != project_->revision()) return reload();
        if (revision_ == document.revision()) return {};
        auto capture = Asset::capture(document.edit.scene(), 0);
        auto result = capture ? Origin::update(*project_, name, *capture) : Status(fail(capture.error()));
        if (!result) return reload() ? result : Status(fail("Cannot restore Origin"));
        revision_ = document.revision();
        projectRevision_ = project_->revision();
        return {};
    }
};
}
