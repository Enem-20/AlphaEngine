#pragma once
#include "Origin.hpp"

namespace Editor {
class OriginSession {
    Document* project_{};
    std::uint64_t revision_{}, projectRevision_{};
    using Asset = Authoring::Origin<LevelFormat>;
    std::string baseline_;
    void previewCamera() {
        auto& edit = document.edit;
        auto& scene = edit.scene();
        bool spatial{}, camera{};
        for (const auto& node : scene.objects)
            if (node.id != cameraId) {
                spatial |= node.spatial();
                camera |= node.hasCamera();
            }
        const int hidden = scene.indexOf(cameraId);
        if (spatial && !camera) {
            if (hidden >= 0) return;
            auto preview = SceneEdits::camera();
            preview.name = "Preview camera";
            scene.append(std::move(preview));
            cameraId = scene.objects.back().id;
        } else if (hidden >= 0) {
            scene.erase(hidden);
            if (edit.index > hidden) --edit.index;
            else if (edit.index == hidden) edit.select({0}, 0);
            cameraId = -1;
        }
    }
    Status reload() {
        auto file = project_->origin(name);
        if (!file) return fail(file.error());
        auto decoded = Asset::decode(*file, validator(project_->catalog));
        if (!decoded) return fail(decoded.error());
        if (auto status = OriginLibrary(*project_).verify(name, *decoded); !status) return status;
        baseline_ = std::move(*file);
        auto& edit = document.edit;
        auto id = edit.object() ? edit.object()->id : 0;
        document.catalog = project_->catalog;
        document.store();
        auto& scene = edit.scene();
        scene = std::move(*decoded);
        cameraId = -1;
        previewCamera();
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
    Status insert(const std::string& asset) {
        if (auto status = sync(); !status) return status;
        auto next = document.edit;
        const auto parent = next.object() && next.object()->id != cameraId ? next.index : 0;
        if (auto status = Origin::attach(*project_, next, asset, parent); !status) return status;
        auto source = Asset::capture(next.scene(), 0);
        if (!source) return fail(source.error());
        if (auto status = Origin::update(*project_, name, *source); !status) return status;
        auto selected = next.object()->id;
        if (auto status = reload(); !status) return status;
        auto& edit = document.edit;
        auto index = edit.scene().indexOf(selected);
        edit.select({index}, index);
        return {};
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
        previewCamera();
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
