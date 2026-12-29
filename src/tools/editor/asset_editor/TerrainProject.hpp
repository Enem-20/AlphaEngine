#pragma once

#include "AssetFingerprint.hpp"
#include "Project.hpp"
#include "StudioDocument.hpp"
#include <Alpha/Engine/Authoring/TerrainScene.hpp>

namespace Editor {
// Keep baking out of the brush path. Each source owns its own immutable
// generation directories, so Undo can restore old models by reference.
class TerrainProject {
    using Path = std::filesystem::path;
    Document* document_{};
    int page_{};
    std::uint64_t revision_{};
    std::string owner_;

    bool owns(std::string_view model) const {
        if (!model.starts_with(owner_)) return false;
        model.remove_prefix(owner_.size());
        return model.size() > 17 && model[16] == '/' &&
               model.substr(0, 16).find_first_not_of("0123456789abcdef") == std::string_view::npos;
    }

    Status persist(Authoring::TerrainBake& bake, std::string source) {
        std::vector<ProjectChange> changes;
        const auto assets = draft.root / "assets";
        for (auto& output : bake.files) {
            auto path = assets / output.path;
            if (draft.files)
                if (auto s = draft.files->check(path); !s) return s;
            std::error_code ec;
            if (std::filesystem::exists(path, ec)) {
                if (!ProjectChanges::inside(assets, path) || (!Vcs::OfflineEdits::drafted(path) &&
                    (std::filesystem::file_size(path, ec) != output.bytes.size() || ec)))
                    return fail("Terrain output was replaced: " + output.path);
                auto disk = Vcs::OfflineEdits::read(path);
                if (!disk || *disk != output.bytes) return fail("Terrain output was edited: " + output.path);
            } else {
                if (ec) return fail("Cannot check " + output.path);
                auto& create = changes.emplace_back();
                create.path = std::move(path);
                create.kind = ProjectChange::Kind::Create;
                create.after = std::move(output.bytes);
            }
        }
        return draft.commit(std::move(source), std::move(changes));
    }

  public:
    StudioDocument<Authoring::Terrain> draft;
    std::string summary;
    Status open(const Path& root, const Path& file, Document& document, StudioFiles* files = nullptr) {
        if (unsigned(document.edit.page) >= document.edit.data.scenes.size()) return fail("Select a scene first");
        document_ = &document;
        page_ = document.edit.page;
        revision_ = document.revision();
        draft.files = files;
        if (auto s = draft.open(root, file, "assets/terrain", "Terrain", ".terrain.json", Authoring::Terrain::decode);
            !s)
            return s;
        owner_ = "models/terrain/" + AssetFingerprint::hash(draft.file.lexically_relative(root).generic_string()) + "_";
        return {};
    }
    Status save() { return draft.commit(draft.value.encode()); }
    Status apply() {
        if (!document_ || document_->edit.page != page_ || document_->revision() != revision_)
            return fail("Scene changed. Reopen terrain to apply it");
        if (draft.files)
            if (auto s = draft.files->requireEdit(document_->sceneFile()); !s) return s;
        auto bytes = draft.value.encode();
        if (!bytes) return fail(bytes.error());
        const auto assets = draft.root / "assets";
        for (const auto& layer : draft.value.layers)
            if (!layer.material.empty() && !ProjectChanges::inside(assets, assets / layer.material))
                return fail("Missing terrain material: " + layer.material);
        // A new meshing algorithm can produce different bytes from the same
        // document. Keep old generation paths intact for Undo and other scenes.
        const auto generation = AssetFingerprint::hash("terrain-v2/" + AssetFingerprint::hash(*bytes));
        auto bake = Authoring::TerrainBake::build(
            draft.value, owner_.substr(std::string_view("models/terrain/").size()) + generation);
        if (!bake) return fail(bake.error());
        auto& edit = document_->edit;
        auto scene = edit.scene();
        std::vector<int> previous;
        for (const auto& obj : scene.objects)
            if (owns(obj.model)) previous.push_back(obj.id);
        auto ids = Authoring::TerrainScene::apply(scene, *bake, previous);
        if (!ids) return fail(ids.error());
        if (auto s = persist(*bake, std::move(*bytes)); !s) return s;
        document_->store("Apply " + draft.file.filename().string());
        edit.scene() = std::move(scene);
        const int index = ids->empty() ? -1 : edit.scene().indexOf(ids->front());
        edit.select({index}, index);
        revision_ = document_->revision();
        summary = std::to_string(bake->tiles.size()) + " tiles   " + std::to_string(bake->triangles) + " tris   " +
                  std::to_string(bake->grass) + " grass   " + std::to_string(bake->trees) + " trees   " +
                  std::to_string((bake->bytes + 1023) / 1024) + " KiB";
        draft.notice("Applied to " + edit.scene().name +
                     ". Save the scene after closing. Rebuild linked navigation in World Editor.");
        return {};
    }
};
} // namespace Editor
