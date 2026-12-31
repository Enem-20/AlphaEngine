#pragma once
#include "AnimationControls.hpp"
#include "AnimationStorage.hpp"
#include <map>

namespace Editor {
// The donor is immutable. Keep destination names until the moment of transfer
// so deleting a sibling or undoing a rig edit cannot redirect a manual binding.
struct AnimationMapping {
    std::map<unsigned,std::string> targets; // empty destination explicitly omits a bone

    static std::string_view local(std::string_view name) {
        const auto split=name.find_last_of(":|/");
        return split==name.npos ? name : name.substr(split+1);
    }
    static auto names(const Anim::Asset& rig) {
        std::map<std::string_view,int> index;
        for (unsigned i=0;i<rig.bones.size();++i) {
            const auto key=local(rig.bones[i].name);
            if (key.empty()) continue;
            const auto [it,inserted]=index.emplace(key,int(i));
            if (!inserted) it->second=-1;
        }
        return index;
    }
    unsigned match(const Anim::Asset& source,const Anim::Asset& destination) {
        const auto candidates=names(destination);
        unsigned added{};
        for (const auto& [key,index]:names(source)) {
            if (index<0 || targets.contains(unsigned(index)) ||
                destination.bone(source.bones[index].name)>=0) continue;
            auto found=candidates.find(key);
            if (found==candidates.end() || found->second<0) continue;
            const auto& name=destination.bones[found->second].name;
            if (std::ranges::any_of(targets,[&](auto& item){return item.second==name;})) continue;
            targets.emplace(unsigned(index),name);
            ++added;
        }
        return added;
    }
    Alpha::Engine::Result<std::vector<Anim::BoneMap>> resolve(const Anim::Asset& destination) const {
        std::vector<Anim::BoneMap> map;
        map.reserve(targets.size());
        for (const auto& [source,name]:targets) {
            if (name.empty()) map.push_back({source,Anim::BoneMap::skip});
            else {
                const int index=destination.bone(name);
                if (index<0) return Alpha::Engine::fail("Choose a replacement for missing bone "+name);
                map.push_back({source,unsigned(index)});
            }
        }
        return map;
    }
};

// Retargeting is an explicit copy into the destination document. The donor is
// read only on selection, never every time a frame of the timeline is drawn.
class AnimationTransfer {
    std::string name_;
    Anim::Asset donor_;
    AnimationMapping mapping_;
    unsigned source_{}, clip_{};
public:
    void draw(Surface& ui,int w,AnimationDocument& d,AnimationControls& c,const AnimationStorage& storage) {
        Box pick{10,10,w,23};
        if (ui.button(pick,name_.empty() ? "Choose source rig" : name_,false,!c.field.active())) {
            StageField::Options list;
            for (const auto& name : storage.rigs()) list.emplace_back(name,name);
            for (const auto& path : storage.sources()) list.emplace_back(path,path);
            if (list.empty()) c.report(Alpha::Engine::fail("Save a rig or add an FBX, GLB or glTF source"));
            else c.field.openMenu(ui,pick,name_,std::move(list),[this,&storage,&d](std::string s)->Status {
                if (s.find('/')!=s.npos) {
                    auto donor=storage.model(s,d.asset().fps);
                    if (!donor) return Alpha::Engine::fail(donor.error());
                    donor_=std::move(donor->asset);
                } else {
                    auto donor=storage.donor(s);
                    if (!donor) return Alpha::Engine::fail(donor.error());
                    donor_=std::move(*donor);
                }
                name_=std::move(s);
                source_=clip_=0;
                mapping_.targets.clear();
                return {};
            });
        }
        if (name_.empty()) {
            ui.text({10,42,w,20},"Load a saved .anim.json",Palette::secondary);
            ui.text({10,64,w,20},"or an FBX, GLB or glTF.",Palette::secondary);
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
        auto target=mapping_.targets.find(source_);
        int selected=0;
        if (target!=mapping_.targets.end()) {
            if (target->second.empty()) selected=1;
            else {
                const int index=d.asset().bone(target->second);
                selected=index<0 ? -1 : index+2;
            }
        }
        auto label=[&](int i)->std::string {
            if (i<0) return "Missing: "+target->second;
            if (!i) return d.asset().bone(donor_.bones[source_].name)<0 ? "Auto (skip)" : "Auto (same name)";
            return i==1 ? "Skip this bone" : d.asset().bones[i-2].name;
        };
        c.choose(ui,{10,147,w,22},label(selected),selected,int(d.asset().bones.size())+2,label,
                 [this,&d](int i)->Status{
                     if (!i) mapping_.targets.erase(source_);
                     else mapping_.targets[source_]=i==1 ? "" : d.asset().bones[i-2].name;
                     return {};
                 });
        ui.text({10,180,w,20},"Overrides   "+std::to_string(mapping_.targets.size()),Palette::secondary);
        if (ui.button({10,207,w,23},"Match local names")) {
            auto count=mapping_.match(donor_,d.asset());
            c.report({},"Added "+std::to_string(count)+" unambiguous bone matches");
        }
        if (ui.button({10,236,w,23},"Clear overrides")) mapping_.targets.clear();
        const auto copy=[&](bool all) {
            auto map=mapping_.resolve(d.asset());
            if (!map) return c.report(Alpha::Engine::fail(map.error()));
            c.report(d.transfer(donor_,clip_,*map,all),all ? "Copied all clips" : "Copied clip");
        };
        if (ui.button({10,267,w,24},"Retarget clip",true)) copy(false);
        if (ui.button({10,297,w,24},"Retarget all ("+std::to_string(donor_.clips.size())+")",
                      false,donor_.clips.size()>1)) copy(true);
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
    int height() const { return panel_==Transfer ? 332 : panel_==Layers ? 300 : 390; }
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
