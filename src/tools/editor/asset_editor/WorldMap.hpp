#pragma once

#include "WorldProject.hpp"
#include "WorldNavigationTool.hpp"
#include <optional>

namespace Editor::World {
// Map rendering uses the same public retained UI as the other studios. Merge
// horizontal walkable cells at bake time instead of creating a widget per cell.
class Map {
    struct Run {
        int x, z, length;
        unsigned island{};
    };
    std::vector<Run> rows_;
    float scale_{}, cx_{}, cz_{};
    int width_{}, height_{};
    int screen(float value) const { return int(std::clamp(std::round(value), -1.e7f, 1.e7f)); }
    int x(float value) const { return screen((value - cx_) * scale_ + width_ * .5f); }
    int y(float value) const { return screen((value - cz_) * scale_ + height_ * .5f); }
    Box rect(float a, float b, float c, float d) const {
        return {x(a), y(b), std::max(1, x(c) - x(a)), std::max(1, y(d) - y(b))};
    }
    bool visible(Box b) const { return b.x < width_ && b.x + b.w > 0 && b.y < height_ && b.y + b.h > 0; }
    Box bounds(const WorldObject& object) const {
        auto p = object.pose.position, h = object.halfBounds();
        return rect(p.x - h.x, p.z - h.z, p.x + h.x, p.z + h.z);
    }
    static WorldPoint point(Vec3 p, bool flat) { return {p.x, flat ? p.y : p.z}; }

  public:
    bool mesh{true}, borders{true}, objects{};
    std::optional<unsigned> highlightedRegion;
    unsigned layer{};
    WorldTile cell(const WorldGrid& g, WorldPoint p) const {
        auto tile = g.at({p.x, p.z});
        if (const auto count = g.layers(tile)) tile.level = std::min(layer, count - 1);
        return tile;
    }
    void fit() { scale_ = 0; }
    void cache(const WorldGrid& g, const NavigationTool* probe = nullptr) {
        rows_.clear();
        layer = std::min(layer, g.maxLayers - 1);
        auto visibleCell = [&](int x, int z) {
            WorldTile tile{x, z};
            if (layer) tile.level = std::min(layer, g.layers(tile) - 1);
            return probe ? probe->label(g,tile) : unsigned(g.walkable(tile));
        };
        for (int z = g.begin.z; z < g.end.z; ++z)
            for (int i = g.begin.x; i < g.end.x;) {
                const unsigned island = visibleCell(i, z);
                if (!island) {
                    ++i;
                    continue;
                }
                int first = i++;
                while (i < g.end.x && visibleCell(i, z) == island) ++i;
                rows_.push_back({first, z, i - first, island});
            }
    }
    void input(Surface& ui, const WorldGrid& g) {
        width_ = ui.width;
        height_ = ui.height;
        if (!scale_) {
            cx_ = (g.begin.x + g.end.x) * .5f * g.pitch;
            cz_ = (g.begin.z + g.end.z) * .5f * g.pitch;
            scale_ = std::max(
                1.e-6f, .9f * std::min(width_ / (g.width() * g.pitch), height_ / ((g.end.z - g.begin.z) * g.pitch)));
        }
        if (!ui.mouse.inside) return;
        if (ui.gestures.held & MiddleButton) {
            cx_ -= ui.gestures.relativeX / scale_;
            cz_ -= ui.gestures.relativeY / scale_;
        }
        if (auto wheel = ui.zoomSteps({0, 0, width_, height_})) {
            auto at = cursor(ui);
            scale_ = std::clamp(scale_ * std::pow(1.18f, std::clamp(wheel, -8.f, 8.f)), 1.e-6f, 1.e6f);
            auto next = cursor(ui);
            cx_ += at.x - next.x;
            cz_ += at.z - next.z;
        }
    }
    WorldPoint cursor(const Surface& ui) const {
        return {cx_ + (ui.mouse.x - width_ * .5f) / scale_, cz_ + (ui.mouse.y - height_ * .5f) / scale_};
    }
    std::optional<unsigned> regionAt(const Surface& ui, const WorldBake& bake) const {
        if (!ui.mouse.inside || !scale_ || !bake.side) return {};
        auto tile = bake.grid.at(cursor(ui)).chunk(bake.side);
        auto it = std::ranges::lower_bound(bake.regions, tile, {}, &WorldRegionData::tile);
        if (it == bake.regions.end() || it->tile != tile) return {};
        return unsigned(it - bake.regions.begin());
    }
    int pick(const Surface& ui, const WorldRoute& route, const WorldGrid& g) const {
        for (int i = int(route.points.size()) - 1; i >= 0; --i) {
            auto p = route.points[i];
            if (g.walkable(g.at(p)) && g.at(p) != cell(g, p)) continue;
            if (std::abs(ui.mouse.x - x(p.x)) <= 7 && std::abs(ui.mouse.y - y(p.z)) <= 7) return i;
        }
        return -1;
    }
    int pick(const Surface& ui, const WorldSource& source) const {
        float area = 1.e30f;
        int hit = -1;
        for (int i = 0; i < int(source.objects.size()); ++i) {
            auto b = bounds(source.objects[i]);
            if (b.contains(ui.mouse.x, ui.mouse.y) && float(b.w) * b.h <= area) {
                hit = i;
                area = float(b.w) * b.h;
            }
        }
        return hit;
    }
    void draw(Surface& ui, const Draft& draft, const WorldSource& source, const WorldBake& bake,
              std::span<const Vec3> path, int route, int selected, int waypoint,
              const NavigationTool* probe = nullptr) const {
        const auto& g = bake.grid;
        int count = 0;
        bool limited = false;
        if (mesh) {
            for (auto row : rows_) {
                auto b = rect(row.x * g.pitch, row.z * g.pitch, (row.x + row.length) * g.pitch, (row.z + 1) * g.pitch);
                if (!visible(b)) continue;
                if (++count > 1500) {
                    limited = true;
                    break;
                }
                ui.fill(b, probe ? probe->color(row.island) : unsigned(Palette::graphEntry));
            }
            if (scale_ * g.pitch > 18) {
                int n = 0;
                auto area = rect(g.begin.x * g.pitch, g.begin.z * g.pitch, g.end.x * g.pitch, g.end.z * g.pitch);
                for (int i = g.begin.x + 1; i < g.end.x && n < 300; ++i) {
                    if (int px = x(i * g.pitch); px > 0 && px < width_) {
                        ui.fill({px, area.y, 1, area.h}, Palette::panel);
                        ++n;
                    }
                }
                for (int i = g.begin.z + 1; i < g.end.z && n < 300; ++i) {
                    if (int py = y(i * g.pitch); py > 0 && py < height_) {
                        ui.fill({area.x, py, area.w, 1}, Palette::panel);
                        ++n;
                    }
                }
            }
        }
        if (borders) {
            count = 0;
            float side = g.pitch * draft.settings.side;
            for (const auto& chunk : bake.regions) {
                auto t = chunk.tile;
                auto b = rect(t.x * side, t.z * side, (t.x + 1) * side, (t.z + 1) * side);
                if (!visible(b)) continue;
                if (++count > 256) {
                    limited = true;
                    break;
                }
                const auto id = unsigned(&chunk - bake.regions.data());
                const auto color = highlightedRegion == id ? Palette::warning : Palette::focus;
                ui.outline(b, color);
                if (highlightedRegion == id && b.w > 6 && b.h > 6)
                    ui.outline({b.x + 2, b.y + 2, b.w - 4, b.h - 4}, color);
                if (b.w >= 105 && b.h >= 45) {
                    ui.text({b.x + 5, b.y + 3, b.w - 10, 20},
                            std::to_string(t.x) + ", " + std::to_string(t.z) + "   " + std::to_string(chunk.bytes()) +
                                " B",
                            Palette::heading);
                }
            }
        }
        if (objects) {
            count = 0;
            for (const auto& object : source.objects) {
                auto b = bounds(object);
                if (!visible(b)) continue;
                if (++count > 220) {
                    limited = true;
                    break;
                }
                ui.outline(b, Palette::muted);
            }
            if (selected >= 0) ui.outline(bounds(source.objects[selected]), Palette::warning);
        }
        count = 0;
        for (unsigned i = 1; i < path.size(); ++i) {
            auto a = point(path[i - 1], draft.flat), b = point(path[i], draft.flat);
            auto line = rect(std::min(a.x, b.x), std::min(a.z, b.z), std::max(a.x, b.x), std::max(a.z, b.z));
            if (!visible(line)) continue;
            if (++count > 650) {
                limited = true;
                break;
            }
            ui.fill({line.x - 1, line.y - 1, line.w + 2, line.h + 2}, Palette::axisZ);
        }
        if (probe) {
            auto mark = [&](const WorldExclusion& cut, unsigned color) {
                const auto area = rect(cut.x0, cut.z0, cut.x1, cut.z1);
                if (visible(area)) ui.outline(area,color);
            };
            const auto& cuts = draft.settings.exclusions;
            for (unsigned i = 0; i < cuts.size(); ++i)
                mark(cuts[i],i == probe->selected ? Palette::warning : Palette::axisX);
            if (const auto edit = probe->rectangle(g,draft.flat)) mark(*edit,Palette::focus);
            if (const auto& hovered = probe->hover; hovered && g.contains(*hovered))
                ui.outline(rect(hovered->x*g.pitch,hovered->z*g.pitch,
                                (hovered->x+1)*g.pitch,(hovered->z+1)*g.pitch),Palette::heading);
        }
        int i = 0;
        const auto& points = probe ? probe->route().points : draft.routes[route].points;
        for (auto p : points) {
            const auto tile = g.at(p);
            if (g.walkable(tile) && tile != cell(g, p)) {
                ++i;
                continue;
            }
            auto color = g.walkable(tile) ? (waypoint == i ? Palette::warning : Palette::text) : Palette::error;
            ui.fill({x(p.x) - 5, y(p.z) - 5, 11, 11}, color);
            ++i;
            ui.text({x(p.x) + 7, y(p.z) - 15, 35, 20}, probe ? (i == 1 ? "A" : "B") : std::to_string(i), color);
        }
        if (limited)
            ui.text({8, height_ - 28, width_ - 16, 24}, "Dense map. Zoom in for all details", Palette::warning);
    }
};
} // namespace Editor::World
