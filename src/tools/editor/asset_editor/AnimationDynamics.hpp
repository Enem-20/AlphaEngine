#pragma once
#include "AnimationControls.hpp"
#include "AnimationStorage.hpp"

namespace Editor {
// Retargeting is an explicit copy into the destination document. The donor is
// read only on selection, never every time a frame of the timeline is drawn.
class AnimationTransfer {
    std::string name_;
    Anim::Asset donor_;
    std::vector<Anim::BoneMap> map_;
    unsigned source_{}, clip_{};
public:
    void draw(Surface& ui,int w,AnimationDocument& d,AnimationControls& c,const AnimationStorage& storage) {
        Box pick{10,10,w,23};
        if (ui.button(pick,name_.empty() ? "Choose source rig" : name_,false,!c.field.active())) {
            StageField::Options list;
            for (const auto& name : storage.rigs()) list.emplace_back(name,name);
            if (list.empty()) c.report(Alpha::Engine::fail("Save a rig in assets/animations first"));
            else c.field.openMenu(ui,pick,name_,std::move(list),[this,&storage](std::string s)->Status {
                auto donor=storage.donor(s);
                if (!donor) return Alpha::Engine::fail(donor.error());
                donor_=std::move(*donor);
                name_=std::move(s);
                source_=clip_=0;
                map_.clear();
                return {};
            });
        }
        if (name_.empty()) {
            ui.text({10,42,w,20},"Load a saved .anim.json",Palette::secondary);
            ui.text({10,64,w,20},"from assets/animations.",Palette::secondary);
            return;
        }
        c.choose(ui,{10,39,w,22},donor_.clips[clip_].name,int(clip_),int(donor_.clips.size()),
                 [&](int i){return donor_.clips[i].name;},
                 [this](int i)->Status{clip_=unsigned(i);return {};});
        ui.text({10,71,w,20},"Source bone",Palette::secondary);
        c.choose(ui,{10,93,w,22},donor_.bones[source_].name,int(source_),int(donor_.bones.size()),
                 [&](int i){return donor_.bones[i].name;},
                 [this](int i)->Status{source_=unsigned(i);return {};});
        ui.text({10,125,w,20},"Destination bone",Palette::secondary);
        auto target=std::ranges::find(map_,source_,&Anim::BoneMap::source);
        int selected=target==map_.end() ? 0 : int(target->target)+1;
        auto label=[&](int i)->std::string {
            if (!i) return d.asset().bone(donor_.bones[source_].name)<0 ? "Auto (skip)" : "Auto (same name)";
            return unsigned(i)<=d.asset().bones.size() ? d.asset().bones[i-1].name : "Choose again";
        };
        c.choose(ui,{10,147,w,22},label(selected),selected,int(d.asset().bones.size())+1,label,
                 [this](int i)->Status{
                     std::erase_if(map_,[this](auto m){return m.source==source_;});
                     if (i) map_.push_back({source_,unsigned(i-1)});
                     return {};
                 });
        ui.text({10,185,w,20},"Overrides   "+std::to_string(map_.size()),Palette::secondary);
        if (ui.button({10,210,w,23},"Clear overrides")) map_.clear();
        if (ui.button({10,241,w,24},"Retarget clip",true))
            c.report(d.transfer(donor_,clip_,map_),"Copied clip to current animation");
    }
};

class AnimationDynamics {
    enum { Keys, Layers, Feet, Bodies, Transfer };
    static constexpr std::string_view titles[]{"Keys and curves","Masked layers","Foot placement","Physical bones","Retarget clip"};
    using Asset=Anim::Asset;
    int panel_{};
    unsigned layer_{};
    AnimationTransfer transfer_;

    template<class T>
    void items(Surface& ui,int w,AnimationDocument& d,AnimationControls& c,std::vector<T> Asset::*member) {
        constexpr bool layer=std::is_same_v<T,Anim::Layer>;
        const auto& list=d.asset().*member;
        auto n=unsigned(list.size());
        auto bone=d.bone;
        auto boneName=[&](int i){return d.asset().bones[i].name;};
        c.choose(ui,{10,10,w,22},boneName(bone),int(bone),int(d.asset().bones.size()),boneName,
                 [&d](int i)->Status{d.bone=unsigned(i);return {};});
        unsigned i=0;
        if constexpr (layer) {
            i=n ? std::min(layer_,n-1) : 0;
            if (n) {
                auto label=[&](int j){
                    auto& item=list[j];
                    return std::to_string(j+1)+"   "+d.asset().bones[item.bone].name+" / "+d.asset().clips[item.clip].name;
                };
                c.choose(ui,{10,38,w,22},label(i),int(i),int(n),label,
                         [this,&d](int j)->Status{layer_=unsigned(j);d.bone=d.asset().layers[j].bone;return {};});
            } else ui.text({10,38,w,22},"Choose a mask root above",Palette::secondary);
        } else {
            while (i<n && list[i].bone!=bone) ++i;
            ui.text({10,38,w,22},i<n ? "Selected bone configured" : "Add settings to this bone",Palette::secondary);
        }
        const char* add=layer ? "+ Layer" : panel_==Feet ? "+ Foot" : "+ Body";
        if (ui.button({10,67,w/2-2,23},add,false,layer || i==n)) {
            auto result=d.edit(add,[&](Asset& a){
                auto& v=a.*member;
                T record{bone};
                if constexpr (layer) {
                    if (!d.tree()) record.clip=d.player.target.index;
                }
                v.push_back(record);
                if constexpr (!layer) std::ranges::sort(v,{},&T::bone);
            });
            if (result && layer) layer_=n;
            c.report(std::move(result));
            return;
        }
        if (ui.button({12+w/2,67,w/2-2,23},"Remove",false,i<n)) {
            c.report(d.edit("Remove setting",[&](Asset& a){
                auto& v=a.*member;
                v.erase(v.begin()+i);
            }));
            return;
        }
        if (i==n) return;
        T item=list[i];
        auto change=[&d,member,i](auto field,auto value) {
            return d.edit("Edit animation property",[&](Asset& a){
                auto& v=a.*member;
                if (i<v.size()) v[i].*field=value;
            });
        };
        auto real=[&](int y,const char* name,float T::*field,double low,double high) {
            c.number(ui,{10,y,w,22},name,item.*field,[change,field](float value){return change(field,value);},
                     {.01,low,high});
        };
        real(98,"Weight",&T::weight,0,1);
        auto input=[](int idx){return idx ? "Animator.input"+std::to_string(idx-1) : std::string("Constant");};
        c.choose(ui,{10,126,w,22},input(item.input+1),item.input+1,5,input,
                 [change](int idx){return change(&T::input,idx-1);});
        if (item.input>=0)
            c.number(ui,{10,154,w,22},"Preview",d.inputs[item.input],[&d,index=item.input](float v)->Status{
                d.inputs[index]=v;
                return {};
            },{.01,0,1});
        if constexpr (layer) {
            c.choose(ui,{10,182,w,22},d.asset().clips[item.clip].name,int(item.clip),int(d.asset().clips.size()),
                     [&](int j){return d.asset().clips[j].name;},
                     [change](int j){return change(&T::clip,unsigned(j));});
            if (ui.button({10,210,w,22},item.additive ? "Additive" : "Override",item.additive))
                c.report(change(&T::additive,!item.additive));
            if (ui.button({10,238,w,22},item.children ? "Bone and children" : "Bone only",item.children))
                c.report(change(&T::children,!item.children));
            if (ui.button({10,266,w,22},"Use selected bone as mask",false,bone!=item.bone))
                c.report(change(&T::bone,bone));
        } else {
            if constexpr (std::is_same_v<T,Anim::Foot>) {
                c.number(ui,{10,182,w,22},"Chain",float(item.chain),[change](float v){return change(&T::chain,unsigned(v));},
                         InspectorNumber::integer(1,16));
                real(210,"Reach",&T::reach,.001,10000);
                real(238,"Clearance",&T::clearance,0,item.reach);
            } else {
                real(182,"Stiffness",&T::stiffness,0,1000);
                real(210,"Damping",&T::damping,0,100);
                real(238,"Radius",&T::radius,0,1000);
            }
            ui.text({10,272,w,19},"Preview ground",Palette::heading);
            c.number(ui,{10,297,w,22},"Height",d.ground.height,[&d](float v)->Status{
                d.ground.height=v; d.physical.clear(); return {};
            },{.01,-10000,10000});
            c.number(ui,{10,325,w,22},"Slope X",d.ground.slopeX,[&d](float v)->Status{
                d.ground.slopeX=v; d.physical.clear(); return {};
            },{.01,-4,4});
            if (ui.button({10,354,w,23},"Reset simulation")) d.physical.clear();
        }
    }
public:
    int select(Surface& ui,Box b,AnimationControls& c) {
        c.choose(ui,b,titles[panel_],panel_,int(std::size(titles)),[](int i){return titles[i];},
                 [this](int i)->Status{panel_=i;return {};});
        return panel_;
    }
    int height() const { return panel_==Transfer ? 278 : panel_==Layers ? 300 : 390; }
    void draw(Surface& ui,int w,AnimationDocument& d,AnimationControls& c,const AnimationStorage& storage) {
        switch (panel_) {
        case Layers: items(ui,w,d,c,&Asset::layers); break;
        case Feet: items(ui,w,d,c,&Asset::feet); break;
        case Bodies: items(ui,w,d,c,&Asset::bodies); break;
        case Transfer: transfer_.draw(ui,w,d,c,storage); break;
        }
    }
};
}
