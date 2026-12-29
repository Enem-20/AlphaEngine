#pragma once

#include "AnimationDocument.hpp"
#include "GraphMenu.hpp"
#include "Surface.hpp"
#include "InspectorNumber.hpp"

namespace Editor {
class AnimationTimeline {
    enum class Action { None, Add, Curve, Remove, Play, Reset };
    GraphMenu<Action> menu_;
    int scroll_{};
    float zoom_{1}, first_{}, down_{}, original_{};
    bool dragging_{}, scrubbing_{};
    unsigned revision_{};
    Anim::Target target_{};
    static void diamond(Surface& ui, int x, int y, unsigned color) {
        ui.fill({x-1,y-5,3,11},color);
        ui.fill({x-3,y-3,7,7},color);
        ui.fill({x-5,y-1,11,3},color);
    }
    static std::string label(float t, unsigned fps) {
        return std::to_string(int(t * fps + .5f));
    }
  public:
    void reset() { *this = {}; }
    bool dragging() const { return dragging_ || scrubbing_; }
    void cancel() { dragging_ = scrubbing_ = false; }
    void zoom(float factor) { zoom_ = std::clamp(zoom_*factor,1.f,256.f); }
    bool menuActive() const { return menu_.active(); }
    Status drawMenu(Surface& ui,const Window* window,AnimationDocument& d) {
        auto choice = menu_.draw(ui,window);
        switch (choice.action) {
        case Action::Add: return d.set(Anim::component(d.pose[d.bone].local,d.channel));
        case Action::Remove: return d.removeKey();
        case Action::Curve:
            if (d.key()) {
                auto key = *d.key();
                key.curve = Anim::Curve(choice.index);
                return d.changeKey(key);
            }
            break;
        case Action::Play: d.play(); break;
        case Action::Reset: reset(); break;
        default: break;
        }
        return {};
    }
    Status draw(Surface& ui, Box b, AnimationDocument& d) {
        if (d.tree() || b.w < 220 || b.h < 55) return {};
        if (revision_ != d.revision() || target_ != d.player.target) {
            if (target_ != d.player.target) reset();
            cancel();
            target_ = d.player.target;
            revision_ = d.revision();
        }
        const int step = 25, top = b.y + step, rows = std::max(1,(b.h-step)/step);
        const int labelWidth = std::clamp(b.w/4,112,230), x = b.x+labelWidth+9, span = b.w-labelWidth-20;
        const float duration = d.duration();
        const auto& tracks = d.clip().tracks;
        auto fps = d.asset().fps;
        const auto wheel = ui.zoomSteps(b);
        if (ui.gestures.control && wheel) {
            const auto ratio = std::clamp((ui.gestures.wheelX-x)/span,0.f,1.f);
            auto under = first_+duration/zoom_*ratio;
            zoom(std::pow(1.25f, wheel));
            first_ = under-duration/zoom_*ratio;
        } else if (!ui.gestures.shift) scroll_ += ui.scroll(b);
        scroll_ = std::clamp(scroll_,0,std::max(0,int(tracks.size())-rows));
        const float visible = duration/zoom_;
        if (!ui.gestures.control) first_ += ui.horizontal(b)*visible*.12f;
        if (d.player.playing && (d.player.time < first_ || d.player.time > first_+visible)) first_ = d.player.time;
        first_ = std::clamp(first_,0.f,duration-visible);
        auto pos = [&](float t){ return x+int(std::round((t-first_)*span/visible)); };
        auto time = [&](float px){ return d.snap(first_+(px-x)*visible/span); };
        ui.fill(b,Palette::background);
        ui.fill({b.x,b.y,b.w,step},Palette::section);
        ui.text({b.x+9,b.y,labelWidth-10,step},"Tracks   "+std::to_string(tracks.size()),Palette::heading);
        if (tracks.empty())
            ui.text({x,top+8,span,24},"Select a channel and add a key",Palette::muted,true);
        for (int n = 0; n < rows && n+scroll_ < int(tracks.size()); ++n) {
            int index = n+scroll_;
            auto& track = tracks[index];
            Box row{b.x,top+step*n,b.w,step-1};
            bool selected = d.channel == track.channel && d.bone == track.bone;
            ui.fill(row,selected ? Palette::selection : (n%2 ? Palette::surface : Palette::panel));
            ui.fill({row.x,row.y,3,row.h},Palette::axisX+unsigned(track.channel)%3);
            auto name = d.asset().bones[track.bone].name + " / " + std::string(Anim::channels[unsigned(track.channel)]);
            ui.text({row.x+8,row.y,labelWidth-10,row.h},name,selected ? Palette::heading : Palette::text);
        }
        ui.separator({x-9,b.y,1,b.h},true);
        int frames = std::max(1,int(std::ceil(visible*fps*65/span)));
        int stride = 1;
        while (stride*10 < frames) stride *= 10;
        stride *= frames <= stride ? 1 : frames <= stride*2 ? 2 : frames <= stride*5 ? 5 : 10;
        for (int f = int(std::ceil(first_*fps/stride))*stride; f <= (first_+visible)*fps+.001f; f += stride) {
            auto tick = pos(float(f)/fps);
            ui.fill({tick,b.y+18,1,b.h-18},Palette::divider);
            ui.text({std::min(tick,b.x+b.w-52),b.y,52,18},std::to_string(f),Palette::muted);
        }
        bool picked{};
        const bool context = graphContext(ui) && ui.hover(b) && !dragging();
        float at = ui.mouse.x < x-8 ? d.player.time : time(ui.mouse.x);
        for (int n = 0; n < rows && n+scroll_ < int(tracks.size()); ++n) {
            auto& track = tracks[n+scroll_];
            const int y = top+step*n;
            Box row{b.x,y,b.w,step};
            bool clicked = ui.click(row);
            if (clicked || (context && ui.hover(row))) {
                d.channel = track.channel;
                d.bone = track.bone;
                d.rest = false;
                d.seek(d.player.time);
                picked = ui.mouse.x < x-8;
            }
            int last = x-10;
            auto k = std::ranges::lower_bound(track.keys,first_,{},&Anim::Key::time);
            for (; k != track.keys.end() && k->time <= first_+visible+.000001f; ++k) {
                int keyX = pos(k->time);
                if (keyX-last < 7) continue;
                last = keyX;
                const bool selected = d.channel == track.channel && d.bone == track.bone;
                const bool held = dragging_ && selected && original_ == k->time;
                Box hit{keyX-6,y+3,13,19};
                if (context && ui.hover(hit)) at = k->time;
                if (ui.click(hit)) {
                    d.seek(k->time);
                    down_ = ui.mouse.x;
                    original_ = k->time;
                    picked = dragging_ = true;
                }
                ui.cursor(hit,CursorShape::ResizeHorizontal);
                if (held) keyX = pos(time(ui.mouse.x));
                if (keyX >= x-5 && keyX <= x+span+5)
                    diamond(ui,keyX,y+12,held || (selected && k->time == d.player.time) ?
                            Palette::activeHandle : ui.hover(hit) ? Palette::heading : Palette::handle);
            }
            if (clicked && !picked && ui.gestures.twice) {
                d.seek(time(ui.mouse.x));
                return d.set(Anim::component(d.pose[d.bone].local,d.channel));
            }
        }
        if (context) {
            d.rest = false;
            d.seek(at);
            menu_.open(ui);
            if (auto* key = d.key()) {
                for (int i=0; i<int(std::size(Anim::curves)); ++i)
                    menu_.add(Anim::curves[i],Action::Curve,int(key->curve)!=i,{},i);
                menu_.add("Remove key",Action::Remove,true,"Del");
            } else menu_.add("Add key",Action::Add,true,"K");
            menu_.add("Play from here",Action::Play,true,"Space");
            menu_.add("Fit timeline",Action::Reset);
        }
        if (ui.click({x-7,b.y,span+15,b.h}) && !picked) scrubbing_ = true;
        const auto mouseX = ui.mouse.released && ui.mouse.hasEdgePositions ? ui.mouse.releaseX : ui.mouse.x;
        if (scrubbing_) d.seek(time(mouseX));
        if (ui.mouse.released || (!ui.mouse.down && !ui.mouse.pressed)) {
            const bool moved = dragging_ && std::abs(mouseX-down_) > 2;
            cancel();
            if (moved && d.key()) {
                auto next = *d.key();
                next.time = time(mouseX);
                if (next.time != original_) return d.changeKey(next);
            }
        }
        int cursor = pos(d.player.time);
        if (cursor >= x && cursor <= x+span) {
            ui.fill({cursor,b.y,1,b.h},Palette::focus);
            int left = std::clamp(cursor-20,x,b.x+b.w-54);
            ui.fill({left,b.y+1,50,17},Palette::accent);
            ui.text({left,b.y+1,50,17},label(d.player.time,fps),Palette::heading,true);
        }
        if (zoom_ > 1) {
            ui.fill({x,b.y+b.h-4,span,3},Palette::inset);
            ui.fill({x+int(span*first_/duration),b.y+b.h-4,std::max(3,int(span/zoom_)),3},Palette::focus);
        }
        return {};
    }
};
}
