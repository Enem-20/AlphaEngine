#pragma once

#include "Project.hpp"
#include <Alpha/Engine/Authoring/AssetImport.hpp>
#include <Alpha/Engine/Authoring/ModelPlacement.hpp>
#include "Surface.hpp"
#include <filesystem>

namespace Editor {
using Alpha::Engine::Authoring::ModelImport;
using Alpha::Engine::Authoring::AssetImport;
class AssetDrop {
    using Path = std::filesystem::path;
    Path held_;
    float x_{}, y_{};

  public:
    static int add(Document& doc, const ModelImport& imported, Vec3 position) {
        doc.store("Add model " + Authoring::ModelPlacement::nameOf(imported));
        return Authoring::ModelPlacement::add(doc.edit.scene(), imported, position);
    }
    static Status check(const Path& folder) {
        auto key = folder / "sample.obj";
        if (auto status = writeDocumentFile(folder / "sample.mtl",
                "newmtl Blue\nKd 0.2 0.4 0.9\nnewmtl Red\nKd 1 0 0\nd 0.5\n"); !status) return status;
        if (auto status = writeDocumentFile(key,
                "mtllib sample.mtl\nv 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nusemtl Blue\nf 1 2 3\nusemtl Red\nf 1 3 4\n"); !status)
            return status;
        auto imported = ModelImport::read(key, "models/sample.obj");
        if (!imported) return fail(imported.error());
        if (imported->parts.size() != 2 || imported->paints.size() != 2 ||
            imported->parts[0].material == imported->parts[1].material) return fail("Model material grouping failed");
        Document doc(folder / "scene.json");
        add(doc, *imported, {});
        const auto& objects = doc.edit.scene().objects;
        if (objects.size() != 2 || objects[1].parent != objects[0].id ||
            !modelPath(objects[0].model) || !modelPath(objects[1].model)) return fail("Model hierarchy import failed");
        doc.undo();
        if (!doc.edit.scene().objects.empty()) return fail("Model import should undo in one step");
        return {};
    }
    void begin(const Path& path, float x, float y) {
        held_ = path;
        x_ = x;
        y_ = y;
    }
    void update(Surface& ui, Box scene, auto&& drop) {
        if (held_.empty()) return;
        bool moved = std::abs(ui.mouse.x - x_) > 4 || std::abs(ui.mouse.y - y_) > 4;
        if (moved && ui.mouse.down) {
            int x = int(ui.mouse.x) + 10, y = int(ui.mouse.y) + 8;
            ui.fill({x, y, 184, 24}, 0x325c87);
            ui.text({x + 5, y, 175, 24}, held_.filename().string());
        }
        if (!ui.mouse.down) {
            auto path = std::exchange(held_, {});
            if (moved && ui.mouse.released && ui.hover(scene)) drop(path);
        }
    }
};
}
