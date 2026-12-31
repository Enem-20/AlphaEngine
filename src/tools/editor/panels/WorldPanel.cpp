#include "WorldPanel.hpp"
#include <cstdio>

namespace Editor {
namespace {
using Item = WorldSamples::Item;
unsigned heat(double value, double peak) {
    const auto ratio = peak ? value / peak : 0;
    return ratio >= .75 ? Palette::error : ratio >= .4 ? Palette::warning :
           ratio >= .1 ? Palette::axisZ : Palette::muted;
}
unsigned level(int lod) {
    return lod < 0 ? Palette::muted : lod == 0 ? Palette::axisX : lod == 1 ? Palette::axisY :
           lod == 2 ? Palette::axisZ : Palette::warning;
}
unsigned resident(const WorldProfile::Region& region) {
    return region.resident ? Palette::success : region.prepared ? Palette::axisZ :
           region.pending ? Palette::warning : Palette::muted;
}
const char* state(const WorldProfile::Region& region) {
    return region.resident ? "Live" : region.prepared ? "Ready" : region.pending ? "Loading" : "Out";
}
void describe(Surface& ui, Box line, const Item& item) {
    if (line.h <= 0) return;
    char text[256];
    std::snprintf(text, sizeof text, "%s   # %llu    %.3f us    %u tris    %s    %s", item.name.c_str(),
                  (unsigned long long)item.id, item.micros, item.triangles,
                  item.lod < 0 ? "-" : item.lod == 0 ? "L0" : item.lod == 1 ? "L1" : item.lod == 2 ? "L2" : "L3",
                  item.collider ? item.collider : "No collider");
    ui.fill(line, Palette::panel);
    ui.text(line, text, Palette::heading);
}
void describe(Surface& ui, Box line, const WorldProfile::Region& region) {
    if (line.h <= 0) return;
    char text[192];
    std::snprintf(text, sizeof text, "Region %u   %s   %u objects   Chunk %u B   RAM %u B   VRAM %u B   State %u B",
                  region.id, state(region), region.count, region.chunk, region.ram, region.vram, region.state);
    ui.fill(line, Palette::panel);
    ui.text(line, text, resident(region));
}
}

void WorldPanel::map(Surface& ui, Box area, Box info) {
    auto& data = *frame_;
    auto axis = [&](Vec3 p) { return data.flat ? p.y : p.z; };
    if (!scale_) {
        float l = 1.e30f, r = -l, t = l, b = r;
        auto include = [&](Vec3 p, float extra) {
            l = std::min(l, p.x - extra);
            r = std::max(r, p.x + extra);
            t = std::min(t, axis(p) - extra);
            b = std::max(b, axis(p) + extra);
        };
        for (const auto& region : data.regions) include(region.center, data.usage.side * .5f);
        for (const auto& item : data.items) include(item.position, 0);
        cx_ = (l + r) * .5f;
        cy_ = (t + b) * .5f;
        scale_ = std::max(1.e-6f, .88f * std::min(area.w / std::max(1.f,r-l), area.h / std::max(1.f,b-t)));
    }
    const int ox = area.x + area.w / 2, oy = area.y + area.h / 2;
    if (ui.hover(area)) {
        if (ui.gestures.held & MiddleButton) {
            cx_ -= ui.gestures.relativeX / scale_;
            cy_ -= ui.gestures.relativeY / scale_;
        }
        if (float wheel = ui.zoomSteps(area)) {
            const float old = scale_;
            scale_ = std::clamp(scale_ * std::pow(1.2f, std::clamp(wheel,-8.f,8.f)), 1.e-6f, 1.e6f);
            cx_ += (ui.mouse.x - ox) * (1/old - 1/scale_);
            cy_ += (ui.mouse.y - oy) * (1/old - 1/scale_);
        }
    }
    auto pixel = [&](float d) { return std::isfinite(d) ? int(std::clamp(std::round(d * scale_), -1.e6f, 1.e6f)) : 0; };
    auto box = [&](Vec3 p, int w, int h) {
        return Box{ox + pixel(p.x - cx_) - w/2, oy + pixel(axis(p) - cy_) - h/2, w, h};
    };
    auto visible = [&](Box b) {
        return b.x < area.x + area.w && b.x + b.w > area.x && b.y < area.y + area.h && b.y + b.h > area.y;
    };
    const Item* highlight{};
    const WorldProfile::Region* hover{};
    const int side = std::max(6, pixel(data.usage.side));
    const double peak = data.items.empty() ? 0 : data.items.front().micros;
    int count{};
    ui.fill(area, Palette::inset);
    ui.region(area, area.x, area.y, area.w, area.h, [&] {
        // Reserve space for the active set, even on maps with thousands of empty cells.
        for (bool active : {true,false})
            for (const auto& region : data.regions) {
                if ((region.resident || region.prepared || region.pending) != active) continue;
                const auto b = box(region.center, side, side);
                if (!visible(b)) continue;
                if (++count > 170) break;
                if (active) ui.fill(b, region.resident ? Palette::graphEntry : Palette::selection);
                ui.outline(b, active || mode_ == Regions ? resident(region) : Palette::divider);
                if (mode_ == Regions && b.w > 38) ui.text(b, std::to_string(region.id), resident(region), true);
                if (ui.hover(b)) hover = &region;
            }
        if (mode_ == Regions) return;
        const Item* picked{};
        int points{};
        for (const auto& item : data.items) {
            if (mode_ == Colliders && !item.collider) continue;
            const auto dot = box(item.position, 7, 7);
            const auto bounds = box(item.position, std::max(9, std::abs(pixel(item.extent.x))),
                                   std::max(9, std::abs(pixel(axis(item.extent)))));
            if (!visible(mode_ == Colliders ? bounds : dot)) continue;
            if (++points > 220) { count = 171; break; }
            auto color = mode_ == Cost ? heat(item.micros, peak) : mode_ == Lod ? level(item.lod) : Palette::focus;
            if (mode_ == Colliders) ui.outline(bounds, Palette::axisY);
            ui.fill(dot, color);
            if (!picked && ui.hover(dot)) picked = &item;
            if (item.id == selected_) highlight = &item;
        }
        if (picked) {
            highlight = picked;
            if (ui.mouse.pressed) selected_ = picked->id;
        }
        if (highlight) {
            ui.fill(box(highlight->position, 7, 7), Palette::focus);
            ui.outline(box(highlight->position, 13, 13), Palette::heading);
        }
    });
    if (count > 170 && area.w > 90) ui.text({area.x+4, area.y+2, area.w-8, 17}, "Zoom for detail", Palette::warning);
    if (highlight) describe(ui, info, *highlight);
    else if (hover) describe(ui, info, *hover);
}

void WorldPanel::table(Surface& ui, Box area, Box info) {
    auto& data = *frame_;
    const bool regions = mode_ == Regions;
    const int rows = std::max(0, (area.h - 19) / 18);
    const auto size = regions ? data.regions.size() : data.items.size();
    offset_ = std::clamp(offset_ + ui.scroll(area), 0, std::max(0, int(size) - rows));
    ui.fill({area.x, area.y, area.w, 18}, Palette::section);
    const int right = area.x + area.w;
    const bool wide = area.w >= 304;
    const int name = area.w - (wide ? 202 : 78);
    ui.text({area.x+3, area.y, name-4, 18}, regions ? "Region" : "Object", Palette::secondary);
    if (wide) {
        ui.text({right-201, area.y, 63, 18}, regions ? "Objects" : "Tris", Palette::secondary);
        ui.text({right-137, area.y, 59, 18}, regions ? "RAM KiB" : "LOD", Palette::secondary);
    }
    ui.text({right-76,area.y,76,18}, regions ? "State" : "CPU us", Palette::secondary);
    for (int i=offset_; i<int(size) && i<offset_+rows; ++i) {
        const Box row{area.x, area.y+19+(i-offset_)*18, area.w, 18};
        if (i % 2 == 0) ui.fill(row, Palette::surface);
        char value[48];
        if (regions) {
            const auto& region = data.regions[i];
            if (ui.click(row)) {
                cx_ = region.center.x;
                cy_ = data.flat ? region.center.y : region.center.z;
            }
            if (ui.hover(row)) {
                ui.fill(row, Palette::hover);
                describe(ui, info, region);
            }
            ui.text({row.x+3,row.y,name-4,18}, std::to_string(region.id));
            if (wide) {
                ui.text({right-201,row.y,63,18}, std::to_string(region.count));
                std::snprintf(value,sizeof value,"%.1f",region.ram/1024.);
                ui.text({right-137,row.y,59,18}, value);
            }
            ui.text({right-76,row.y,76,18}, state(region), resident(region));
        } else {
            const auto& item = data.items[i];
            if (ui.click(row)) {
                selected_ = selected_ == item.id ? 0 : item.id;
                cx_ = item.position.x;
                cy_ = data.flat ? item.position.y : item.position.z;
            }
            if (item.id == selected_) ui.fill(row, Palette::selection);
            if (ui.hover(row)) {
                ui.fill(row, Palette::hover);
                describe(ui, info, item);
            }
            ui.text({row.x+3,row.y,name-4,18}, item.name, item.collider ? Palette::axisY : Palette::text);
            if (wide) {
                ui.text({right-201,row.y,63,18}, std::to_string(item.triangles));
                ui.text({right-137,row.y,59,18}, item.lod < 0 ? "-" : std::to_string(item.lod), level(item.lod));
            }
            std::snprintf(value,sizeof value,"%.3f",item.micros);
            ui.text({right-76,row.y,76,18}, value, heat(item.micros, data.items.front().micros));
        }
    }
}

void WorldPanel::draw(Surface& ui, Box box, bool recording) {
    if (box.h < 19 || box.w < 118) return;
    requested_ = recording;
    if (!frame_) {
        ui.text({box.x, box.y, box.w, 18}, "Start Play and Record to inspect the live world.", Palette::secondary);
        return;
    }
    const auto& usage = frame_->usage;
    int x = box.x;
    auto button = [&](const char* label, int width, View view) {
        if (x + width <= box.x + box.w && ui.button({x,box.y,width,20},label,mode_==view)) {
            mode_ = view;
            offset_ = 0;
            selected_ = 0;
        }
        x += width + 3;
    };
    button("Heat",46, Cost);
    button("LOD",44, Lod);
    button("Colliders",72, Colliders);
    button("Regions",69, Regions);
    if (box.w >= 300 && ui.button({x,box.y,42,20}, "Fit")) { scale_ = 0; selected_ = 0; }
    char text[196];
    const int header = box.w >= 675 ? 24 : 44;
    const int left = header == 24 ? x+49 : box.x;
    std::snprintf(text,sizeof text,"%s   %u/%u live   RAM %.1f / %.1f   VRAM %.1f / %.1f KiB",
                  frame_->dropped ? "Partial" : running_ && recording ? "Now" : "Last", usage.resident, usage.total,
                  usage.ram/1024., usage.peakRam/1024., usage.vram/1024., usage.peakVram/1024.);
    if (box.h >= header) ui.text({left,box.y+header-22,box.x+box.w-left,20}, text,
                                frame_->dropped ? Palette::warning : Palette::secondary);
    if (box.h < header + 35) return;
    Box info{box.x, box.y + box.h - 19, box.w, 18};
    constexpr const char* help[]{"Object CPU    Blue to red = low to high    Wheel zoom    MMB pan",
                                 "Red L0    Green L1    Blue L2    Amber L3    Grey = no mesh",
                                 "Collider bounds    Green names have colliders    Click a row to focus",
                                 "Green live    Blue prepared    Amber loading    Grey inactive"};
    if (mode_ == Regions && usage.stateBudget) {
        std::snprintf(text, sizeof text, "State %.1f + history %.1f / %.1f KiB",
                      usage.activeState/1024., usage.history/1024., usage.stateBudget/1024.);
        ui.text(info, text, Palette::secondary);
    } else ui.text(info, help[mode_], Palette::secondary);
    Box body{box.x, box.y+header, box.w, box.h-header-21};
    if ((mode_ == Regions || frame_->items.empty()) && frame_->regions.empty()) {
        ui.text(body, mode_ == Regions ? "No streaming world in this scene." : "No render samples or colliders.",
                Palette::muted, true);
        return;
    }
    int width = box.w >= 490 ? std::clamp(box.w/2, 304, 410) : 0;
    map(ui, {body.x, body.y, body.w-width-(width ? 5 : 0), body.h}, info);
    if (width) table(ui, {body.x+body.w-width,body.y,width,body.h}, info);
}
}
