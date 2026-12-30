#pragma once
#include "AnimationDocument.hpp"
#include "GraphMenu.hpp"
#include "StageField.hpp"

namespace Editor {
class AnimationControls {
    struct AnyOption { bool operator()(auto) const { return true; } };
  public:
    StageField field;
    std::string message;
    bool failed{};
    void report(Status result, std::string success = {}) {
        failed = !result;
        message = result ? std::move(success) : std::move(result).error();
    }
    void number(Surface& ui, Box box, std::string_view label, float value, auto apply,
                InspectorNumber motion = {}, bool showLabel = true) {
        auto parse = [motion](std::string_view input, float& v) {
            auto end = input.data()+input.size();
            auto read = std::from_chars(input.data(),end,v);
            return read.ec == std::errc{} && read.ptr == end && std::isfinite(v) &&
                   v >= motion.minimum && v <= motion.maximum && (!motion.integral || std::round(v) == v);
        };
        field.draw(ui,box,label,InspectorNumber::text(value,true),[apply,parse](std::string input)->Status {
            float v{};
            if (!parse(input,v)) return fail("Invalid number");
            return apply(v);
        },StageField::Type::Number,{},showLabel,nullptr,[motion,parse](std::string_view input)->Status {
            float v{};
            if (!parse(input,v)) return fail(motion.hint());
            return {};
        },motion);
    }
    template<class Filter=AnyOption>
    void choose(Surface& ui, Box b, std::string_view caption, int selected, int count, auto name, auto change,
                Filter allowed={}) {
        if (ui.button(b,"",false,count > 0 && !field.active())) {
            StageField::Options rows;
            for (int i = 0; i < count; ++i)
                if (allowed(i)) rows.emplace_back(name(i),std::to_string(i));
            field.openMenu(ui,b,std::to_string(selected),std::move(rows),[this,change](std::string input)->Status{
                int selected{};
                std::from_chars(input.data(),input.data()+input.size(),selected);
                report(change(selected));
                return {};
            });
        }
        ui.text({b.x+7,b.y,b.w-28,b.h},caption,Palette::text);
        ui.text({b.x+b.w-19,b.y,16,b.h},"v",Palette::secondary,true);
    }
    template<class Filter=AnyOption>
    void target(Surface& ui, Box b, AnimationDocument& d, Anim::Target current, unsigned blends, auto apply,
                Filter allowed={}) {
        auto clips = unsigned(d.asset().clips.size());
        auto at = [clips](unsigned i){return Anim::Target{i < clips ? i : i-clips,i >= clips};};
        choose(ui,b,d.name(current),int(current.index+(current.tree ? clips : 0)),int(clips+blends),
            [&](int i) {return std::string(unsigned(i) < clips ? "Clip   " : "Tree   ") + d.name(at(i));},
            [at,apply](int index){return apply(at(index));},
            [&](int index){return allowed(at(index));});
    }
};

class AnimationBlendPanel {
    enum class Action { None, Preview, Open, Add, Remove };
    GraphMenu<Action> menu_;
    int scroll_{};
    bool moving_{};
    float preview_{};
    static unsigned nearest(const auto& items, float v) {
        auto p = std::ranges::lower_bound(items,v,{},&Anim::Branch::threshold);
        return unsigned(p-items.begin());
    }
  public:
    bool dragging() const { return moving_; }
    void cancel() { moving_ = false; }
    bool menuActive() const { return menu_.active(); }
    void drawMenu(Surface& ui, const Window* window, AnimationDocument& d, AnimationControls& c) {
        switch (menu_.draw(ui,window).action) {
        case Action::Preview:
            c.report(d.edit("Blend value",[&](auto& a) {
                auto& blend = a.blends[d.player.target.index];
                blend.value = blend.branches[d.branch].threshold;
            }));
            break;
        case Action::Open: d.select(d.blend().branches[d.branch].target); break;
        case Action::Add: c.report(d.addBranch()); break;
        case Action::Remove: c.report(d.removeBranch()); break;
        default: break;
        }
    }
    void draw(Surface& ui, Box b, AnimationDocument& d, AnimationControls& c) {
        if (b.h < 85 || b.w < 355) return;
        auto& tree = d.blend();
        auto& items = tree.branches;
        const int sliderLeft = b.x+18, span = b.w-36, y = b.y+24;
        const float low = items.front().threshold, high = std::max(low+.001f,items.back().threshold);
        auto pos = [&](float value){return sliderLeft+int(std::clamp((value-low)/(high-low),0.f,1.f)*span);};
        ui.fill(b,Palette::background);
        ui.fill({sliderLeft,y,span,3},Palette::muted);
        for (auto& child : items)
            ui.fill({pos(child.threshold)-3,y-4,7,11},Palette::secondary);
        if (ui.click({b.x,b.y,b.w,50})) moving_ = true;
        if (moving_) {
            preview_ = low+std::clamp((ui.mouse.x-sliderLeft)/span,0.f,1.f)*(high-low);
            if (!ui.mouse.down || ui.mouse.released) {
                cancel();
                if (preview_ != tree.value) c.report(d.edit("Blend parameter",[&](auto& data){
                    data.blends[d.player.target.index].value = preview_;
                }));
                return;
            }
            std::array<float,Anim::File::maxBlends> params{};
            for (unsigned i = 0; i < d.asset().blends.size(); ++i) params[i] = d.asset().blends[i].value;
            params[d.player.target.index] = preview_;
            Anim::sample(d.asset(),d.player.target,d.player.time,d.pose,params);
        }
        const float value = moving_ ? preview_ : tree.value;
        int cursor = pos(value);
        ui.fill({sliderLeft,y,cursor-sliderLeft,3},Palette::focus);
        ui.fill({cursor-3,y-8,7,18},Palette::activeHandle);
        ui.text({sliderLeft,b.y+2,span,16},tree.name+"   "+InspectorNumber::text(value,true),Palette::heading,true);
        ui.text({sliderLeft,y+9,100,17},InspectorNumber::text(low,true),Palette::muted);
        ui.text({sliderLeft+span-72,y+9,80,17},InspectorNumber::text(high,true),Palette::muted,true);
        int row = 32, rows = (b.h-57)/row;
        scroll_ = std::clamp(scroll_+ui.scroll(b),0,std::max(0,int(items.size())-rows));
        int offset = int(nearest(items,value));
        const int nodeW = std::clamp(b.w/4,88,180);
        const int x = b.x+nodeW+46, top = b.y+54, mid = top+std::min(rows,int(items.size()))*row/2;
        ui.fill({b.x+9,mid-17,nodeW,34},Palette::selection);
        ui.text({b.x+11,mid-16,nodeW-4,32},tree.name,Palette::heading,true);
        ui.fill({x-38,mid,20,2},Palette::focus);
        const bool context = graphContext(ui) && ui.hover(b) && !c.field.active();
        bool hit{};
        for (int n = 0; n < rows && n+scroll_ < int(items.size()); ++n) {
            int i = scroll_+n, topY = top+n*row;
            auto& item = items[i];
            float weight{};
            if (i == offset)
                weight = i == 0 ? 1 : (value-items[i-1].threshold)/(item.threshold-items[i-1].threshold);
            else if (i == offset-1)
                weight = offset == int(items.size()) ? 1 : (items[i+1].threshold-value)/(items[i+1].threshold-item.threshold);
            auto color = weight > 0 ? Palette::focus : Palette::muted;
            const int h = topY+row/2;
            ui.fill({x-20,std::min(h,mid),2,std::abs(h-mid)+2},Palette::muted);
            ui.fill({x-20,h,20,2},color);
            Box node{x,topY,b.w-nodeW-54,row-2};
            if (context && ui.hover({x-20,topY,node.w+20,node.h})) {
                d.branch = unsigned(i);
                hit = true;
            }
            if (ui.button(node,"",unsigned(i)==d.branch)) d.branch = unsigned(i);
            ui.text({x+8,topY+2,67,row-6},InspectorNumber::text(item.threshold,true),Palette::secondary);
            ui.text({x+75,topY+2,node.w-130,row-6},d.name(item.target),Palette::heading);
            ui.text({x+node.w-53,topY+2,50,row-6},std::to_string(int(weight*100+.5f))+"%",Palette::text,true);
            ui.fill({x,topY+row-5,int(node.w*weight),3},Palette::success);
        }
        if (context) {
            menu_.open(ui);
            if (hit) {
                menu_.add("Set blend to input",Action::Preview,items[d.branch].threshold != tree.value);
                menu_.add("Open source",Action::Open);
            }
            menu_.add("Add input",Action::Add,items.size()<64);
            if (hit) menu_.add("Remove input",Action::Remove,items.size()>1);
        }
    }
};
}
