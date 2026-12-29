#pragma once

#include "Surface.hpp"
#include <Alpha/Engine/Authoring/DebugDraw.hpp>

namespace Editor {
class DebugDrawPanel {
    using Draw = Alpha::Engine::Authoring::DebugDraw;
    struct Item { Draw::Layer layer; std::string_view name, compact; };
    static constexpr Item items[]{
        {Draw::Bounds,"Bounds","Bnd"}, {Draw::Colliders,"Colliders","Col"}, {Draw::Rays,"Rays","Ray"},
        {Draw::Vision,"Vision","FOV"}, {Draw::Lights,"Lights","Lit"}, {Draw::Paths,"Paths","Path"}
    };
    unsigned mask_{}, lastCount_{};
    bool selected_{};
    Draw draw_;
    bool prepared_{};

public:
    bool enabled() const { return mask_ != 0; }
    bool enabled(Draw::Layer layer) const { return (mask_ & layer) != 0; }
    void toggle(Draw::Layer layer) { mask_ ^= layer; }
    bool selectedOnly() const { return selected_; }
    void clear() {
        lastCount_ = prepared_ ? draw_.size() : 0;
        prepared_ = false;
    }
    Draw* current() { return prepared_ ? &draw_ : nullptr; }
    Draw* begin(Runtime& runtime, Box area, std::uint64_t selection) {
        prepared_ = false;
        if (!enabled() || area.w < 4 || area.h < 4 || (selected_ && !selection)) return nullptr;
        draw_.begin(runtime.overlay(),area.x,area.y,area.w,area.h,mask_,selected_ ? selection : 0);
        prepared_ = true;
        return &draw_;
    }
    void draw(Surface& ui, Box toolbar, Box area, bool playing, bool custom) {
        const unsigned lines = playing ? lastCount_ : prepared_ ? draw_.size() : 0;
        const bool wide = toolbar.w >= 229;
        const bool medium = toolbar.w >= 184;
        const int selection = wide ? 110 : medium ? 72 : 34;
        const int reset = wide ? 60 : toolbar.w >= 90 ? 53 : 23;
        const auto caption = wide ? "Selected only" : medium ? "Selected" : "Sel";
        if (ui.button({toolbar.x,toolbar.y,selection,toolbar.h},caption,selected_)) selected_ = !selected_;
        if (ui.button({toolbar.x+selection+3,toolbar.y,reset,toolbar.h},reset < 53 ? "X" : "Clear",false,enabled()))
            mask_ = 0;
        const int start = selection + reset + 11;
        const Box status{toolbar.x+start,toolbar.y,toolbar.w-start,toolbar.h};
        if (status.w >= 48) {
            if (!playing) ui.text(status,status.w >= 164 ? "Play for runtime layers" : "Scene",Palette::secondary);
            else if (!custom) ui.text(status,status.w >= 176 ? "Default scene geometry" : "Default",Palette::secondary);
            else ui.text(status,std::to_string(enabled() ? lines : 0) + (status.w >= 76 ? " lines" : ""),Palette::secondary);
        }
        if (area.w < 120 || area.h < 16) return;
        const int cols = area.w >= 528 || area.h < 38 ? 6 : area.w >= 264 || area.h < 58 ? 3 : 2;
        const int rows = int(std::size(items)) / cols;
        const int w = std::min(114,area.w/cols), h = std::min(24,(area.h+2)/rows);
        int n = 0;
        for (auto [layer,name,compact] : items) {
            Box b{area.x+(n%cols)*w,area.y+(n/cols)*h,w-3,h-2};
            const bool supported = custom || layer == Draw::Bounds || layer == Draw::Colliders ||
                                   (playing && layer == Draw::Paths);
            const auto title = w >= 88 ? name : w >= 47 ? compact : name.substr(0,1);
            if (ui.button(b,title,enabled(layer),supported)) toggle(layer);
            ui.fill({b.x+3,b.y+4,3,b.h-8},Draw::color(layer));
            ++n;
        }
        if (area.h >= rows*h+19 && enabled()) {
            const auto hint = area.w < 236 ? (selected_ ? "Selection only" : "All objects") :
                selected_ ? (playing ? "Select an entity in Entities" : "Select an object in Hierarchy") :
                            "Showing all objects";
            const auto limit = area.w < 352 ? "Line limit reached" : "Line budget reached. Filter by selection or layer.";
            ui.text({area.x+4,area.y+rows*h,area.w-10,19},lines >= Draw::capacity ? limit : hint,Palette::secondary);
        }
    }
};
}
