#pragma once
#include "WorldProject.hpp"
#include <optional>

namespace Editor::World {
// The editor asks WorldGrid for neighbours exactly as the route solver does.
// Labels are computed on entering the tool or after a bake, never per draw.
class NavigationTool {
    std::vector<unsigned> labels_, sizes_;
    std::optional<WorldTile> corner_;
    WorldRoute route_;
    std::vector<Vec3> path_;
    unsigned start_{}, finish_{}, edges_{}, isolated_{};
    double distance_{};
    bool blocking_{}, allHeights_{};
    std::string warning_;

    static WorldPoint point(const WorldGrid& grid, WorldTile tile, bool flat) {
        auto p = grid.center(tile);
        if (!flat) p.y = grid.heights[grid.index(tile)];
        return p;
    }
    void clear() {
        corner_.reset();
        start_ = finish_ = edges_ = 0;
        distance_ = 0;
        path_.clear();
        route_.points.clear();
        warning_.clear();
    }
public:
    std::optional<WorldTile> hover;
    unsigned selected{};
    std::string_view hint() const {
        if (!warning_.empty()) return warning_;
        if (blocking_) return corner_ ? "Click the opposite corner. The rectangle includes both cells."
                                       : "Click the first corner of a navigation exclusion";
        if (!start_) return "Click a start cell to highlight all reachable surfaces";
        if (!finish_) return "Click the destination cell. You can switch floors first.";
        return "Click to start a new test or save the result as a route";
    }
    bool warning() const { return !warning_.empty(); }
    auto path() const { return std::span<const Vec3>(path_); }
    const WorldRoute& route() const { return route_; }
    unsigned islands() const { return unsigned(sizes_.size()); }
    unsigned size(unsigned id) const { return id && id <= sizes_.size() ? sizes_[id-1] : 0; }
    unsigned label(const WorldGrid& grid, WorldTile tile) const {
        return grid.walkable(tile) ? labels_[grid.index(tile)] : 0;
    }
    unsigned color(unsigned id) const {
        if (start_) return id == start_ ? Palette::graphEntry : Palette::section;
        if (size(id) == 1) return Palette::match;
        return id % 2 ? Palette::graphEntry : Palette::selection;
    }
    void scan(const WorldGrid& grid) {
        clear();
        hover.reset();
        labels_.assign(grid.heights.size(),0);
        sizes_.clear();
        isolated_ = 0;
        std::vector<int> pending;
        for (int i = 0; i < int(labels_.size()); ++i) {
            if (labels_[i] || grid.heights[i] == WorldGrid::absent) continue;
            const auto id = islands() + 1;
            labels_[i] = id;
            pending.push_back(i);
            unsigned count{};
            while (!pending.empty()) {
                auto current = grid.tile(pending.back());
                pending.pop_back();
                ++count;
                const auto x = current.x, z = current.z;
                for (auto adjacent : {WorldTile{x+1,z},WorldTile{x-1,z},WorldTile{x,z+1},WorldTile{x,z-1}}) {
                    const auto next = grid.neighbor(current,adjacent);
                    if (next == grid.end) continue;
                    const auto index = grid.index(next);
                    if (labels_[index]) continue;
                    labels_[index] = id;
                    pending.push_back(index);
                }
            }
            sizes_.push_back(count);
            isolated_ += count == 1;
        }
    }
    bool canSave() const { return start_ && finish_ && !path_.empty() && edges_ && !warning(); }
    void probe(const WorldGrid& grid, WorldTile tile, bool flat) {
        if (!grid.walkable(tile)) { warning_ = "Choose a walkable cell"; return; }
        if (!start_ || finish_) {
            clear();
            start_ = label(grid,tile);
            route_.points.push_back(point(grid,tile,flat));
            return;
        }
        finish_ = label(grid,tile);
        route_.points.push_back(point(grid,tile,flat));
        if (start_ != finish_) {
            warning_ = "Different islands. Check step, clearance and obstacles.";
            return;
        }
        auto found = WorldRouter::find(grid,route_);
        if (!found) { warning_ = found.error(); return; }
        warning_.clear();
        edges_ = unsigned(found->size() - 1);
        for (unsigned i = 1; i < found->size(); ++i) {
            const auto dh = grid.heights[grid.index((*found)[i])] - grid.heights[grid.index((*found)[i-1])];
            distance_ += std::hypot(double(grid.pitch),double(dh));
        }
        path_ = WorldRouter::corners(grid,*found,flat);
    }
    std::optional<WorldExclusion> rectangle(const WorldGrid& grid, bool flat) const {
        if (!corner_ || !hover || !grid.contains(*hover)) return {};
        const auto a = *corner_, b = *hover;
        WorldExclusion result{std::min(a.x,b.x)*grid.pitch, std::min(a.z,b.z)*grid.pitch,
                              (std::max(a.x,b.x)+1)*grid.pitch, (std::max(a.z,b.z)+1)*grid.pitch};
        if (!flat && !allHeights_) {
            result.elevation = grid.heights[grid.index(a)];
            result.tolerance = std::max(.001f,grid.step);
        }
        return result;
    }
    bool click(const WorldGrid& grid, StudioDocument<Draft>& doc) {
        if (!hover || !grid.contains(*hover)) return false;
        if (!blocking_) {
            probe(grid,*hover,doc.value.flat);
            return false;
        }
        auto& areas = doc.value.settings.exclusions;
        if (areas.size() >= WorldExclusion::limit) { warning_ = "Remove an exclusion before adding more"; return false; }
        if (!corner_) {
            if (!doc.value.flat && !allHeights_ && !grid.walkable(*hover)) {
                warning_ = "Start on the target floor or select all floors";
                return false;
            }
            warning_.clear();
            corner_ = hover;
            return false;
        }
        auto area = rectangle(grid,doc.value.flat);
        if (!area || !area->valid()) { warning_ = "Invalid exclusion area"; return false; }
        if (std::ranges::find(areas,*area) != areas.end()) {
            clear();
            warning_ = "This area is already excluded";
            return false;
        }
        doc.checkpoint();
        selected = unsigned(areas.size());
        areas.push_back(*area);
        clear();
        return true;
    }

    enum class Edit { None, Rebuild, Route };
    Edit panel(Surface& ui, int& y, StudioDocument<Draft>& doc, const WorldGrid* grid) {
        auto& areas = doc.value.settings.exclusions;
        auto line = [&](const std::string& text, unsigned tone = Palette::secondary) {
            ui.text({10,y,296,21},text,tone);
            y += 23;
        };
        if (ui.button({10,y,94,24},"Probe",!blocking_)) { blocking_ = false; clear(); }
        if (ui.button({110,y,98,24},"Exclude",blocking_)) { blocking_ = true; clear(); }
        if (ui.button({214,y,92,24},"Reset")) clear();
        y += 28;
        if (grid) {
            line(std::to_string(islands()) + " islands    " + std::to_string(isolated_) + " isolated cells");
            if (hover && grid->contains(*hover)) {
                auto tile = *hover;
                auto id = label(*grid,tile);
                line("Cell " + std::to_string(tile.x) + ", " + std::to_string(tile.z) +
                     (id ? "    Y " + Output::number(grid->heights[grid->index(tile)]) : "    Blocked"),
                     id ? Palette::heading : Palette::warning);
                line(id ? "Island " + std::to_string(id) + "    " + std::to_string(size(id)) + " cells" :
                          "No surface at this position");
            } else {
                line("Move over the map to inspect a cell", Palette::muted);
                y += 23;
            }
        }
        if (blocking_) {
            if (!doc.value.flat) {
                if (ui.button({10,y,141,24},"Picked height",!allHeights_)) { allHeights_ = false; clear(); }
                if (ui.button({157,y,149,24},"All floors",allHeights_)) { allHeights_ = true; clear(); }
                y += 28;
            }
        } else {
            line(start_ ? "A #" + std::to_string(start_) + "    " + std::to_string(size(start_)) + " reachable cells" :
                          "A    Pick start");
            line(finish_ ? "B #" + std::to_string(finish_) + (finish_ == start_ ? "    Connected" : "    No connection") :
                           "B    Pick goal", finish_ && finish_ != start_ ? Palette::warning : Palette::secondary);
            line(std::to_string(edges_) + " steps    Length " + Output::number(float(distance_)));
            if (ui.button({10,y,296,24},"Create route from test",false,grid && canSave() && doc.value.routes.size() < 32)) {
                doc.checkpoint();
                doc.value.routes.push_back(route_);
                return Edit::Route;
            }
            y += 28;
        }
        if (areas.empty()) return Edit::None;
        selected = std::min(selected,unsigned(areas.size()-1));
        if (ui.button({10,y,30,24},"<",false,selected > 0)) --selected;
        if (ui.button({208,y,30,24},">",false,selected+1 < areas.size())) ++selected;
        ui.text({43,y,162,24},"Exclusion " + std::to_string(selected+1) + " / " + std::to_string(areas.size()));
        if (ui.button({242,y,64,24},"Drop")) {
            doc.checkpoint();
            areas.erase(areas.begin()+selected);
            return Edit::Rebuild;
        }
        y += 28;
        const auto& area = areas[selected];
        line(Output::number(area.x0) + ", " + Output::number(area.z0) + "  to  " +
             Output::number(area.x1) + ", " + Output::number(area.z1));
        if (!doc.value.flat)
            line(area.elevation == WorldPoint::automatic ? "All floors" :
                "Y " + Output::number(area.elevation) + " +/- " + Output::number(area.tolerance));
        return Edit::None;
    }
};
}
