#pragma once

#include "TerrainProject.hpp"
#include "TerrainMap.hpp"
#include <charconv>

namespace Editor {
class TerrainStudio {
    TerrainProject project_;
    TerrainMap map_;
    TerrainBrush brush_;
    int scroll_{}, content_{};
    std::vector<std::string> materials_{""};

    void reset() {
        map_.invalidate();
        project_.summary.clear();
    }
    void checkpoint() {
        project_.draft.checkpoint();
        reset();
    }
    static std::string number(float v) {
        char digits[32];
        auto end = std::to_chars(digits, digits + sizeof(digits), v, std::chars_format::general, 5);
        return {digits, end.ptr};
    }
    void inspector(Surface& ui) {
        int y = 4, w = ui.width - 16;
        auto& t = project_.draft.value;
        auto text = [&](std::string_view title, unsigned color = Palette::heading) {
            ui.text({8, y, w, 24}, title, color);
            y += 26;
        };
        auto arrows = [&](std::string_view label, std::string_view value, bool decrease = true, bool increase = true) {
            ui.text({8, y, w - 143, 24}, label);
            int diff = 0;
            if (ui.button({w - 132, y, 28, 23}, "-", false, decrease)) diff = -1;
            ui.text({w - 104, y, 84, 23}, value, Palette::text, true);
            if (ui.button({w - 20, y, 28, 23}, "+", false, increase)) diff = 1;
            y += 26;
            return diff;
        };
        auto change = [&](std::string_view label, auto& value, float low, float high, float step, bool record = true) {
            if (auto diff = arrows(label, number(float(value)), value > low, value < high)) {
                if (record) checkpoint();
                value = std::clamp(float(value) + diff * step * (ui.gestures.control ? 10 : 1), low, high);
            }
        };
        text("Brush");
        change("Radius", brush_.radius, .75f, 64, .25f, false);
        change("Strength", brush_.strength, .05f, 1, .05f, false);
        if (brush_.tool == Authoring::TerrainTool::Flatten) {
            change("Height", brush_.target, -10000, 10000, .25f, false);
            text("Right click samples height", Palette::text);
        }
        text("Paint layer");
        for (unsigned i = 0; i < t.layers.size(); ++i) {
            int x = 8 + (w * int(i)) / 4;
            auto& layer = t.layers[i];
            if (ui.button({x, y, w / 4 - 3, 27}, std::to_string(i + 1), i == brush_.layer)) {
                brush_.layer = i;
                brush_.tool = Authoring::TerrainTool::Paint;
            }
            ui.rawFill({x + 4, y + 5, 10, 17}, layer.color);
        }
        y += 31;
        auto& layer = t.layers[brush_.layer];
        auto& material = layer.material;
        const int n = int(materials_.size());
        int slot = int(std::ranges::find(materials_, material) - materials_.begin());
        if (int diff = arrows("Material",
                              slot == 0   ? "Vertex tint"
                              : slot == n ? "Missing"
                                          : std::to_string(slot),
                              n > 1 || slot, n > 1 || slot)) {
            checkpoint();
            material = materials_[(slot + n + diff) % n];
        }
        if (!material.empty())
            text(std::filesystem::path(material).filename().string(), slot == n ? Palette::warning : Palette::text);
        for (unsigned i = 0; i < 3; ++i) {
            const int shift = int(16 - 8 * i);
            int v = (layer.color >> shift) & 255;
            if (int d = arrows(i == 0 ? "Red" : i == 1 ? "Green" : "Blue", std::to_string(v), v > 0, v < 255)) {
                checkpoint();
                layer.color = (layer.color & ~(255u << shift)) |
                              (unsigned(std::clamp(v + d * (ui.gestures.control ? 32 : 4), 0, 255)) << shift);
            }
        }
        auto toggle = [&](std::string_view title, bool& flag) {
            if (ui.button({8, y, w, 24}, title, flag)) {
                checkpoint();
                flag = !flag;
            }
            y += 28;
        };
        toggle("Grow on this layer", layer.vegetation);
        text("Vegetation per cell");
        change("Grass", t.grass, 0, 1, .05f);
        change("Trees", t.trees, 0, 1, .005f);
        if (int diff = arrows("Seed", std::to_string(t.seed), t.seed > 0, t.seed < 0xffffffffu)) {
            checkpoint();
            t.seed += diff;
        }
        text("Geometry");
        if (int d = arrows("Cells", std::to_string(t.cells), t.cells > t.minCells, t.cells < t.maxCells)) {
            checkpoint();
            auto cells = std::clamp(d > 0 ? t.cells * 2 : t.cells / 2, t.minCells, t.maxCells);
            if (auto s = t.resize(cells); !s) project_.draft.error(s.error());
            map_.fit();
        }
        change("Cell size", t.pitch, .05f, 100, .25f);
        change("Tile side", t.tile, t.minTile, t.maxTile, 1);
        change("Origin X", t.originX, -1000, 1000, 1);
        change("Origin Y", t.originY, -1000, 1000, 1);
        change("Origin Z", t.originZ, -1000, 1000, 1);
        change("Middle LOD", t.medium, 1, std::max(1.f, t.distant - 1), 1);
        change("Far LOD", t.distant, std::min(t.medium + 1, 1000000.f), 1000000, 1);
        toggle("Mesh collision (Physics 3D)", t.collision);
        text("Ctrl + / - changes by 10 steps", Palette::text);
        content_ = y + 8;
    }

  public:
    Status open(const std::filesystem::path& root, const std::filesystem::path& file, Document& doc,
                StudioFiles* files = nullptr) {
        if (auto s = project_.open(root, file, doc, files); !s) return s;
        auto assets = root / "assets";
        std::error_code ec;
        using Iterator = std::filesystem::recursive_directory_iterator;
        for (Iterator it(assets / "materials", std::filesystem::directory_options::skip_permission_denied, ec);
             !ec && it != Iterator{}; it.increment(ec)) {
            const auto& path = it->path();
            if (path.extension() == ".mat" && ProjectChanges::inside(assets, path))
                materials_.push_back(path.lexically_relative(assets).generic_string());
        }
        std::ranges::sort(materials_);
        return {};
    }
    bool active() const { return project_.draft.active(); }
    auto editPath() const { return project_.draft.editPath(); }
    bool dirty() const { return project_.draft.dirty(); }
    void draw(Surface& ui, const std::vector<TextInput::Input>&, Window* window, float, GameFrame& frame) {
        auto& doc = project_.draft;
        if (!doc.chrome(ui, window, "Terrain Editor", [&] { return project_.save(); }, [&] { reset(); }, false)) return;
        ui.fill({0, 44, ui.width, 38}, Palette::panel);
        if (ui.width < 680 || ui.height < 260) {
            ui.text({12, 46, ui.width - 24, 28}, "Enlarge the window to edit terrain", Palette::warning);
            return;
        }
        int x = 8;
        unsigned id = 0;
        for (auto label : {"Raise", "Lower", "Smooth", "Flatten", "Paint"}) {
            auto tool = Authoring::TerrainTool(id++);
            if (ui.button({x, 50, 72, 26}, label, brush_.tool == tool)) brush_.tool = tool;
            x += 76;
        }
        if (ui.button({x + 6, 50, 56, 26}, "Fit")) map_.fit();
        if (ui.button({ui.width - 170, 50, 160, 26}, "Apply to scene", true)) {
            if (auto s = project_.apply(); !s) doc.error(s.error());
        }
        Box panel{ui.width - 275, 82, 275, ui.height - 115};
        ui.fill(panel, Palette::panel);
        scroll_ = std::clamp(scroll_ + ui.scroll(panel) * 42, 0, std::max(0, content_ - panel.h));
        ui.region(panel, 0, scroll_, panel.w, panel.h, [&] { inspector(ui); });
        if (map_.draw(ui, frame, {0, 82, panel.x, panel.h - 32}, doc, brush_)) project_.summary.clear();
        if (auto height = std::exchange(map_.hovered, {})) brush_.target = *height;
        ui.text({12, ui.height - 64, panel.x - 20, 26},
                project_.summary.empty() ? "Drag to brush    Wheel to zoom    MMB to pan" : project_.summary,
                Palette::heading);
    }
};
} // namespace Editor
