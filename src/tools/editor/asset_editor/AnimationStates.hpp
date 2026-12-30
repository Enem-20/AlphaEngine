#pragma once
#include "AnimationControls.hpp"
#include "AnimationGraph.hpp"

namespace Editor {
class AnimationStates {
    int scroll_{};
    unsigned input_{};
    AnimationGraph diagram_;
    static constexpr std::string_view triggers[]{"Above","Below","Finished"};
    static void edge(Surface& ui, Box row, AnimationDocument& d, AnimationControls& c, unsigned index) {
        auto e = d.asset().transitions[index];
        bool active = d.player.target == e.from;
        int x = row.x+4, y = row.y+2, width = (row.w-470)/2;
        ui.fill(row,active ? Palette::selection : Palette::inset);
        auto modify = [&d,index](auto change) {
            if (index >= d.asset().transitions.size()) return Status(fail("Select a transition"));
            auto edge = d.asset().transitions[index];
            change(edge);
            return d.replaceTransition(index,edge);
        };
        auto target = [&](int left, bool source) {
            c.target(ui,{left,y,width,23},d,source ? e.from : e.to,unsigned(d.asset().blends.size()),
                [modify,source](Anim::Target target) {
                    return modify([&](auto& t){(source ? t.from : t.to) = target;});
                },[&](Anim::Target target){
                    auto option = e;
                    (source ? option.from : option.to) = target;
                    return !Anim::File::transitionError(d.asset(),option);
                });
        };
        target(x,true);
        x += width+3;
        if (e.trigger != Anim::Trigger::Finished)
            c.number(ui,{x,y,38,23},"Input",float(e.input),[modify](float f){
                return modify([&](auto& t){t.input=unsigned(f);});
            },InspectorNumber::integer(0,Anim::File::maxInputs-1),false);
        c.choose(ui,{x+42,y,92,23},triggers[unsigned(e.trigger)],int(e.trigger),3,[](int i){ return std::string(triggers[i]); },
            [modify](int i){return modify([&](auto& t){t.trigger=Anim::Trigger(i);});},
            [&](int i) {
                auto option = e;
                option.trigger = Anim::Trigger(i);
                return !Anim::File::transitionError(d.asset(),option);
            });
        if (e.trigger != Anim::Trigger::Finished)
            c.number(ui,{x+138,y,71,23},"Threshold",e.threshold,[modify](float f) {
                return modify([&](auto& t){t.threshold=f;});
            },{.01,-1000000,1000000},false);
        c.number(ui,{x+215,y,66,23},"Fade",e.fade,[modify](float f) {
            return modify([&](auto& t){t.fade=f;});
        },{.01,0,30},false);
        ui.fill({x+286,y+10,29,2},active ? Palette::focus : Palette::secondary);
        ui.text({x+309,y,13,23},">",Palette::text,true);
        target(x+325,false);
        x += 329+width;
        if (ui.button({x,y,68,23},"Start",active)) {
            d.select(e.from);
            d.seek(0);
            d.play();
        }
        if (ui.button({x+72,y,54,23},"Delete"))
            c.report(AnimationGraph::remove(d,index));
    }

  public:
    bool graph{true};
    void diagram(Surface& ui,Box bounds,AnimationDocument& d,AnimationControls& c) {
        diagram_.draw(ui,bounds,d,c,input_,scroll_);
    }
    void cancel() { diagram_.cancel(); }
    bool interacting() const { return graph && (diagram_.linking() || diagram_.dragging()); }
    void deleteTransition(AnimationDocument& d, AnimationControls& c) {
        if (graph) diagram_.deleteTransition(d,c);
    }
    bool menuActive() const { return diagram_.menuActive(); }
    void drawMenu(Surface& ui,const Window* window,AnimationDocument& d,AnimationControls& c) {
        diagram_.drawMenu(ui,window,d,c,scroll_);
    }
    void draw(Surface& ui, Box b, AnimationDocument& d, AnimationControls& c) {
        auto& asset = d.asset();
        int x = b.x+9, y = b.y+1;
        int total = int(asset.transitions.size());
        if (ui.button({x,y,102,23},"+ Transition",false,
                      asset.clips.size()+asset.blends.size()>1 && Anim::File::canAddTransition(asset))) {
            Anim::Target destination;
            if (d.player.target == destination)
                destination = asset.clips.size()>1 ? Anim::Target{1} : Anim::Target{0,true};
            c.report(AnimationGraph::connect(d,d.player.target,destination,input_));
            if (!c.failed) scroll_ = d.selectedTransition = total;
            return;
        }
        ui.text({x+110,y,80,23},"Test input",Palette::heading);
        c.number(ui,{x+189,y,45,23},"Index",float(input_),[this](float f)->Status {
            input_ = unsigned(f);
            return {};
        },InspectorNumber::integer(0,Anim::File::maxInputs-1),false);
        c.number(ui,{x+238,y,65,23},"Test value",d.inputs[input_],[&d,i=input_](float f)->Status {
            d.inputs[i]=f;
            return {};
        },{.01,-1000000,1000000},false);
        if (ui.button({x+308,y,36,23},"0")) d.inputs[input_]=0;
        if (ui.button({x+347,y,36,23},"1")) d.inputs[input_]=1;
        ui.text({x+397,y,95,23},"Root motion",Palette::heading);
        auto label = [&](int i){return i ? asset.bones[i-1].name : std::string("None");};
        c.choose(ui,{x+493,y,161,23},label(asset.motionRoot+1),asset.motionRoot+1,int(asset.bones.size()+1),
            label,[&d](int i){return d.edit("Root motion",[&](auto& a){a.motionRoot=i-1;});});
        if (asset.motionRoot>=0 && b.w>940)
            ui.text({x+672,y,b.w-681,23},"Delta  "+InspectorNumber::text(d.delta.x,true)+"   "+
                InspectorNumber::text(d.delta.y,true)+"   "+InspectorNumber::text(d.delta.z,true),Palette::secondary);
        if (!total) {
            ui.text({x,y+31,b.w-18,22},"Choose a clip or tree, add a transition and press Play to test.",Palette::muted);
            return;
        }
        int width=(b.w-488)/2;
        ui.text({x+4,y+25,width,21},"From",Palette::heading);
        ui.text({x+width+7,y+25,320,21},"ID      Condition     Threshold   Fade (s)",Palette::heading);
        ui.text({x+width+332,y+25,width,21},"To",Palette::heading);
        int rows = std::max(1,(b.h-48)/29);
        scroll_ = std::clamp(scroll_+ui.scroll(b),0,std::max(0,total-rows));
        int hit = -1;
        for (int i=0; i<rows && i+scroll_<int(d.asset().transitions.size()); ++i) {
            Box row{x,y+47+i*29,b.w-18,27};
            if (graphContext(ui) && ui.hover(row) && !c.field.active()) hit = i + scroll_;
            edge(ui,row,d,c,unsigned(i+scroll_));
        }
        if (hit >= 0) diagram_.edgeMenu(ui,d,hit,scroll_);
    }
};
}
