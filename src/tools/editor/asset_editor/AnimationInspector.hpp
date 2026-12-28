#pragma once
#include "AnimationControls.hpp"
#include "AnimationDynamics.hpp"

namespace Editor {
class AnimationInspector {
    using Channel = Anim::Channel;
    int scroll_{};
    AnimationDynamics dynamics_;
    int panel_{};
    static constexpr Channel planar[]{Channel::X,Channel::Y,Channel::Roll,Channel::ScaleX,Channel::ScaleY};
    static void curve(Surface& ui, Box b, const Anim::Asset::Track& track, float current, float duration) {
        ui.fill(b,Palette::inset);
        float values[72], low = 1e30f, high = -1e30f;
        for (int i = 0; i < 72; ++i) {
            auto value = Anim::evaluate(track.keys,duration*i/71);
            low = std::min(low,value);
            high = std::max(high,value);
            values[i] = value;
        }
        int last{};
        for (int i = 0; i < 72; ++i) {
            float v = high > low ? (values[i]-low)/(high-low) : .5f;
            int y = b.y+4+int((1-v)*(b.h-9));
            if (i == 0) last = y;
            ui.fill({b.x+2+i*(b.w-6)/71,std::min(y,last),std::max(2,(b.w-6)/71),std::abs(y-last)+2},Palette::success);
            last = y;
        }
        ui.fill({b.x+int((b.w-1)*current/duration),b.y,1,b.h},Palette::focus);
    }
    static void tree(Surface& ui, int w, AnimationDocument& d, AnimationControls& c) {
        const auto& tree = d.blend();
        const auto selected = d.branch;
        const auto index = d.player.target.index;
        const auto& item = tree.branches[selected];
        c.number(ui,{10,47,w,22},"Value",tree.value,[&d,index](float v){
            return d.edit("Blend value",[&](auto& a){a.blends[index].value = v;});
        });
        ui.text({10,84,w,22},"Input   "+std::to_string(selected+1),Palette::heading);
        c.target(ui,{10,110,w,23},d,item.target,index,[&d,index,selected](Anim::Target t){
            return d.edit("Change input",[&](auto& a){a.blends[index].branches[selected].target = t;});
        });
        c.number(ui,{10,140,w,22},"Threshold",item.threshold,[&d,index,selected](float v){
            auto status = d.edit("Set threshold",[&](auto& a){
                auto& branches = a.blends[index].branches;
                branches[selected].threshold = v;
                std::ranges::sort(branches,{},&Anim::Branch::threshold);
            });
            if (status) d.branch = unsigned(std::ranges::find(d.blend().branches,v,&Anim::Branch::threshold) -
                                           d.blend().branches.begin());
            return status;
        });
        if (ui.button({10,176,w/2-2,23},"+ Input",false,tree.branches.size() < 64)) {
            c.report(d.edit("Add input",[&](auto& a) {
                auto& list = a.blends[index].branches;
                list.push_back({list.back().threshold+1,{}});
            }));
            d.branch = unsigned(d.blend().branches.size()-1);
            return;
        }
        if (ui.button({12+w/2,176,w/2-2,23},"Remove",false,tree.branches.size() > 1))
            c.report(d.edit("Remove input",[&](auto& a) {
                auto& list = a.blends[index].branches;
                list.erase(list.begin()+selected);
            }));
        ui.text({10,220,w,19},"Drag the parameter to mix clips.",Palette::muted);
        ui.text({10,241,w,19},"Select a node to change its input.",Palette::muted);
    }
    static void bone(Surface& ui,int w,AnimationDocument& d,AnimationControls& c) {
        const auto index = d.bone;
        auto& bone = d.asset().bones[index];
        c.choose(ui,{10,47,w-84,22},bone.name,int(index),int(d.asset().bones.size()),
                 [&](int i){return d.asset().bones[i].name;},[&d](int i)->Status{
                     d.bone = unsigned(i);
                     return {};
                 });
        if (ui.button({w-68,47,38,22},"+",false,d.asset().bones.size() < Anim::File::maxBones)) {
            c.report(d.addBone(true));
            return;
        }
        if (ui.button({w-26,47,36,22},"-",false,d.asset().bones.size() > 1)) {
            c.report(d.removeBone());
            return;
        }
        c.field.draw(ui,{10,76,w,22},"Bone name",bone.name,[&d,index](std::string name){
            return d.edit("Rename bone",[&](auto& a){a.bones[index].name = std::move(name);});
        });
        if (d.rest) {
            auto parent = [&](int i)->std::string_view {return i ? std::string_view(d.asset().bones[i-1].name) : "No parent";};
            ui.text({10,106,75,22},"Parent",Palette::muted);
            c.choose(ui,{86,106,w-76,22},parent(bone.parent+1),bone.parent+1,int(index+1),parent,
                     [&d,index](int i){return d.edit("Reparent",[&](auto& a){a.bones[index].parent=i-1;});});
            c.number(ui,{10,135,w,22},"Length",bone.length,[&d,index](float length){
                return d.edit("Bone length",[&](auto& a){a.bones[index].length = length;});
            },{.01,.001,10000});
            int y = 167;
            for (int i = 0; i < (d.asset().spatial ? 9 : 5); ++i) {
                Channel channel = d.asset().spatial ? Channel(i) : planar[i];
                auto value = Anim::component(d.pose[index].local,channel);
                c.number(ui,{10,y,w,22},Anim::channels[unsigned(channel)],value,[&d,index,channel](float v){
                    return d.edit("Bind pose",[&](auto& a){Anim::component(a.bones[index].bind,channel)=v;});
                });
                y += 27;
            }
            return;
        }
        c.choose(ui,{10,108,w,22},Anim::channels[unsigned(d.channel)],int(d.channel),9,
                 [](int i){return Anim::channels[i];},[&d](int i)->Status{d.channel=Channel(i);return {};});
        float value = Anim::component(d.pose[index].local,d.channel);
        c.number(ui,{10,138,w,22},"Value",value,[&d](float v){return d.set(v);});
        auto key = d.key();
        if (ui.button({10,167,w/2-2,22},"+ Key",false,!key)) {
            c.report(d.set(value));
            return;
        }
        if (ui.button({12+w/2,167,w/2-2,22},"Delete key",false,key)) {
            c.report(d.removeKey());
            return;
        }
        if (key) {
            c.number(ui,{10,198,w,22},"Time (s)",key->time,[&d,next=*key](float v) {
                auto k = next;
                k.time = v;
                return d.changeKey(k);
            },{1./d.asset().fps,0,d.duration()});
            ui.text({10,226,96,22},"To next key",Palette::muted);
            c.field.selector(ui,{108,226,w-98,22},"Curve",Anim::curves,int(key->curve),[&d,&c,next=*key](int i){
                auto k = next;
                k.curve = Anim::Curve(i);
                c.report(d.changeKey(k));
            });
            auto tangent = [&](int y,bool out){
                c.number(ui,{10,y,w,22},out ? "Out slope" : "In slope",out ? key->outSlope : key->inSlope,
                         [&d,next=*key,out](float v) {
                    auto k = next;
                    (out ? k.outSlope : k.inSlope) = v;
                    return d.changeKey(k);
                });
            };
            tangent(255,false);
            tangent(282,true);
        } else ui.text({10,200,w,23},"Select a diamond to edit its curve.",Palette::muted);
        if (auto t = d.track()) curve(ui,{10,key ? 314 : 232,w,73},*t,d.player.time,d.duration());
    }
  public:
    void draw(Surface& ui, Box b, AnimationDocument& d, AnimationControls& c, const AnimationStorage& storage) {
        ui.fill(b,Palette::panel);
        int chosen=dynamics_.select(ui,{b.x+10,b.y+5,b.w-20,23},c);
        if (chosen!=panel_) { panel_=chosen; scroll_=0; }
        b.y+=30;
        b.h-=30;
        const int height = panel_ ? dynamics_.height() : d.tree() && !d.rest ? 275 : d.rest ? 422 : 405;
        scroll_ = std::clamp(scroll_+ui.scroll(b)*28,0,std::max(0,height-b.h));
        ui.region(b,0,scroll_,b.w,height,[&] {
            int w = b.w-20;
            if (panel_) { dynamics_.draw(ui,w,d,c,storage); return; }
            auto target = d.player.target;
            c.field.draw(ui,{10,10,w,24},target.tree ? "Tree" : "Clip",d.name(target),
                         [&d,target](std::string name) {
                return d.edit("Rename motion",[&](auto& a) {
                    auto& member = target.tree ? a.blends[target.index].name : a.clips[target.index].name;
                    member = std::move(name);
                });
            });
            if (d.tree() && !d.rest) tree(ui,w,d,c);
            else bone(ui,w,d,c);
        });
        if (b.h < height)
            ui.fill({b.x+b.w-3,b.y+scroll_*b.h/height,3,b.h*b.h/height},Palette::muted);
    }
};
}
