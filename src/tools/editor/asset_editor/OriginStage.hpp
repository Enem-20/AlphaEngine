#pragma once

#include "Origin.hpp"
#include "CanvasView.hpp"
#include "ScenePreview.hpp"
#include "SceneView.hpp"
#include "ObjectTree.hpp"

namespace Editor {
class OriginStage {
    Document doc_{{}};
    TransformTool tool_;
    CanvasView canvas_;
    SceneView world_;
    ObjectTree tree_;
    ScenePreview preview_;
    bool focus_{true};
    void select(int index) {
        doc_.edit.select({index}, index);
        preview_.clearSelection();
    }

  public:
    std::string name;
    explicit OriginStage(Surface& ui) : canvas_(doc_, ui, tool_) { tool_.toggleGizmo(); }
    Status open(Document& projectDoc, const std::string& asset) {
        auto file = projectDoc.origin(asset);
        if (!file) return fail(file.error());
        auto decoded = Authoring::Origin<LevelFormat>::decode(*file, validator(projectDoc.catalog));
        if (!decoded) return fail(decoded.error());
        name = asset;
        auto& scene = doc_.edit.scene();
        scene = std::move(*decoded);
        if (scene.objects.front().spatial() && !scene.spatial())
            scene.append({"Preview camera", "Camera", 0, 0, 60, 100, "#ffffff", 500});
        select(0);
        return {};
    }
    Scene& scene() { return doc_.edit.scene(); }
    void hierarchy(Surface& ui, int width, int bottom) {
        tree_.draw(
            ui, width, bottom, doc_, false,
            [&](int i, bool, bool, const std::vector<int>&) {
                select(i);
                focus_ = ui.gestures.twice;
            },
            [](bool) {}, [](const auto&, int) {});
    }
    void inspector(Surface& ui, int x, int w, auto&& inspect) {
        auto* obj = doc_.edit.object();
        if (!obj) return;
        ui.text({x, 176, w, 24}, obj->name, 0x93c5f5);
        ui.text({x, 204, w, 24}, obj->role);
        ui.text({x, 232, w, 24}, "Components", 0xaaaaaa);
        int y = 260;
        if (auto* item = preview_.selected()) {
            ui.text({x, y, w, 25}, item->components, 0x93c5f5);
            y += 27;
        }
        for (const auto& c : obj->components) {
            if (y > ui.height - 48) break;
            if (c.type.starts_with("UI/")) {
                if (ui.button({x, y, w, 24}, "View " + c.type))
                    inspect(
                        PreviewSource{obj->id, c.type, project.root / "src/ui" / c.type.substr(3), c.material});
            } else
                ui.text({x, y, w, 24}, c.type);
            y += 27;
        }
    }
    Status draw(Runtime& runtime, Surface& ui, Box region, Box view, Navigation nav, PreviewTiles& tiles,
                bool& styled, auto&& spriteFor, auto&& material, const DraftSource auto& drafts, bool refresh,
                bool& close) {
        ui.fill({region.x, region.y, region.w, 31}, 0x303030);
        int x = region.x + 5, y = region.y + 4;
        if (ui.button({x, y, 64, 23}, "Scene")) {
            close = true;
            return {};
        }
        if (ui.button({x + 70, y, 62, 23}, "Focus") || std::exchange(focus_, false)) nav.focus = true;
        if (ui.button({x + 138, y, 46, 23}, "Fit")) nav.reset = true;
        if (region.w > 280) ui.text({x + 195, y, region.w - 204, 23}, "Origin / " + name, 0x93c5f5);
        if (refresh || first_) {
            preview_.refresh(scene(), drafts, view, 0, -1);
            first_ = false;
        }
        auto pick = [&](int index, bool) { select(index); };
        auto group = [&](std::vector<int>, int active, int) { select(active); };
        const bool pressed = ui.mouse.pressed;
        if (!nav.moving() && ui.click(view) &&
            preview_.pick(view, int(ui.mouse.x), int(ui.mouse.y),
                          [&](const auto& source) { select(scene().indexOf(source.owner)); }))
            ui.mouse.pressed = false;
        Status status;
        if (scene().spatial()) {
            status = world_.draw(runtime, ui, {view.x, view.y, unsigned(view.w), unsigned(view.h)}, doc_, tool_,
                                 nav, tiles, pick, group, material);
        } else {
            const float scale =
                std::min(float(view.w) / scene().canvasWidth, float(view.h) / scene().canvasHeight);
            status = canvas_.draw(
                runtime.draw(), nav,
                {view, {region.x, region.y + 31, region.w, region.h - 31}, scale, false, true, false, true},
                styled, pick, group, spriteFor, material);
        }
        ui.mouse.pressed = pressed;
        preview_.draw(runtime.draw(), view, [&](const char* path) { return material(path) != nullptr; });
        preview_.outline(ui, view);
        if (!preview_.error.empty()) ui.text({view.x + 5, view.y + 5, view.w - 10, 23}, preview_.error, 0xff9988);
        return status;
    }

  private:
    bool first_{true};
};
}
