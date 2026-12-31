#pragma once
#include <Alpha/Engine/AnimationFile.hpp>
#include <Alpha/Engine/AnimationPhysics.hpp>
#include "AnimationLayout.hpp"
#include "UndoTree.hpp"
#include <memory>
#include <optional>

namespace Editor {
namespace Anim = Alpha::Engine::Animation;
class AnimationDocument {
    using Asset = Anim::Asset;
    using Channel = Anim::Channel;
    using Status = Alpha::Engine::Status;
    using Clock = Anim::Player;
    struct LayoutChange {
        AnimationLayout other;
        Anim::Target active;
        // UndoTree charges once on append. Keep that charge stable when undo swaps sides.
        std::size_t bytes = other.nodes.capacity()*sizeof(AnimationLayout::Position) +
                            other.selection.capacity()*sizeof(int);
    };
    struct Snapshot {
        std::shared_ptr<const Asset> before, after;
        int selectedTransition{-1};
        std::unique_ptr<LayoutChange> layout;
        std::size_t retainedBytes() const {
            const auto& data = *after;
            std::size_t bytes = data.bones.capacity() * sizeof(Asset::Bone);
            if (layout) bytes += sizeof(LayoutChange) + layout->bytes;
            for (auto& b : data.bones) bytes += b.name.capacity();
            for (auto& clip : data.clips) {
                bytes += sizeof(clip) + clip.name.capacity() + clip.tracks.capacity() * sizeof(Asset::Track);
                for (auto& track : clip.tracks) bytes += track.keys.capacity() * sizeof(Anim::Key);
            }
            for (auto& tree : data.blends)
                bytes += sizeof(tree) + tree.name.capacity() + tree.branches.capacity() * sizeof(Anim::Branch);
            return bytes + data.transitions.capacity() * sizeof(Anim::Transition) + data.skinSource.capacity()
                   + data.layers.capacity()*sizeof(Anim::Layer) + data.feet.capacity()*sizeof(Anim::Foot)
                   + data.bodies.capacity()*sizeof(Anim::Body);
        }
    };
    UndoTree<Snapshot, 80, 16*1024*1024> history_;
    std::shared_ptr<const Asset> current_;
    bool unsaved_{};
    void sync() {
        auto& data = asset();
        if (!data.duration(player.target)) player.target = {};
        bone = std::min<unsigned>(bone, data.bones.size()-1);
        branch = tree() ? std::min<unsigned>(branch, blend().branches.size()-1) : 0;
        player.playing = false;
        player.transition = 0;
        pose.resize(data.bones.size());
        seek(player.time);
    }
    static std::string unique(const Asset& data, std::string name, bool bone = false) {
        Anim::Target target;
        if (bone ? data.bone(name) < 0 : !data.find(name,target)) return name;
        for (unsigned i = 2;; ++i) {
            auto next = name + " " + std::to_string(i);
            if (bone ? data.bone(next) < 0 : !data.find(next,target)) return next;
        }
    }
    static auto trackAt(auto& clip, unsigned bone, Channel channel) {
        return std::ranges::find_if(clip.tracks, [=](auto& t) { return t.bone == bone && t.channel == channel; });
    }
    Status addState(std::string label, std::optional<Anim::Transition> incoming, auto append) {
        if (incoming && !Anim::File::canAddTransition(asset())) return Alpha::Engine::fail("Transition limit reached");
        const auto source = incoming ? incoming->from : player.target;
        if (!asset().duration(source)) return Alpha::Engine::fail("Select a source state");
        Anim::Target state;
        auto status = edit(incoming ? "Create state and transition" : std::move(label),[&](Asset& data){
            state = append(data,source);
            if (incoming) {
                incoming->to = state;
                data.transitions.push_back(*incoming);
            }
        });
        if (status) select(state);
        return status;
    }
  public:
    AnimationLayout layout;
    int selectedTransition{-1};
    Clock player;
    std::vector<Anim::Pose> pose;
    std::vector<Anim::BodyState> physical;
    Anim::GroundPlane ground{};
    unsigned bone{}, branch{};
    Channel channel{Channel::Roll};
    float fade{.25f};
    bool rest{};
    bool machine{};
    std::array<float,Anim::File::maxInputs> inputs{};
    Alpha::Engine::Vec3 delta{};
    const Asset& asset() const { return *current_; }
    unsigned revision() const { return history_.head(); }
    bool dirty() const { return unsaved_ || revision() != history_.saved(); }
    void saved() { unsaved_ = false; history_.markSaved(); }
    bool tree() const { return player.target.tree; }
    const Asset::Clip& clip() { return asset().clips[player.target.index]; }
    const Asset::Blend& blend() { return asset().blends[player.target.index]; }
    float duration() { return asset().duration(player.target); }
    const std::string& name(Anim::Target target) {
        return target.tree ? asset().blends[target.index].name : asset().clips[target.index].name;
    }
    bool canUndo(bool redo) const { return history_.target(redo) != 0; }
    void undo(bool redo) {
        if (history_.visit(history_.target(redo),[&](auto& entry,bool forward) {
            current_ = forward ? entry.after : entry.before;
            std::swap(selectedTransition,entry.selectedTransition);
            if (entry.layout) {
                std::swap(layout,entry.layout->other);
                std::swap(player.target,entry.layout->active);
            }
        })) sync();
    }
    void install(Asset data, bool fresh = false) {
        history_.reset();
        current_ = std::make_shared<const Asset>(std::move(data));
        layout = {};
        selectedTransition = -1;
        player = {};
        bone = branch = 0;
        channel = Channel::Roll;
        rest = false;
        machine = false;
        inputs = {};
        ground = {};
        delta = {};
        unsaved_ = fresh;
        sync();
    }
    static Asset create(bool example, bool spatial = false) {
        using enum Channel;
        Asset data;
        data.spatial = spatial;
        data.bones.push_back({"Root"});
        data.clips.push_back({"Idle",2,true,{}});
        if (!example) return data;
        data.bones[0].bind.rotation.z = 90;
        data.bones.push_back({"Arm",0,{{1,0,0},{0,0,-115}},.85f});
        data.bones.push_back({"Hand",1,{{.85f,0,0},{0,0,40}},.65f});
        data.clips[0].tracks = {{0,ScaleX,{{0,1},{1,1.05f},{2,1}}},{1,Roll,{{0,-115},{1,-108},{2,-115}}}};
        data.clips.push_back({"Wave",2,true,{{1,Roll,{{0,-65},{1,-50},{2,-65}}},
                                               {2,Roll,{{0,42},{.5f,97},{1,42},{1.5f,97},{2,42}}}}});
        if (spatial) data.clips.back().tracks.push_back({0,Yaw,{{0,-30},{1,30},{2,-30}}});
        data.blends.push_back({"Intensity",2,.5f,{{0,{0}},{1,{1}}}});
        return data;
    }
    Status edit(std::string label, auto change) {
        auto next = std::make_shared<Asset>(asset());
        change(*next);
        if (auto status = Anim::File::validate(*next); !status) return status;
        Snapshot changeSet{current_,next,selectedTransition,{}};
        if (AnimationLayout::changed(asset(),*next)) {
            changeSet.layout = std::make_unique<LayoutChange>(layout,player.target);
            layout.reconcile(asset(),*next,player.target);
            selectedTransition = -1;
        }
        if (next->transitions.size()!=asset().transitions.size()) selectedTransition = -1;
        history_.append(std::move(label),std::move(changeSet));
        current_ = std::move(next);
        sync();
        return {};
    }
    Status connect(Anim::Transition edge) {
        if (!Anim::File::canAddTransition(asset())) return Alpha::Engine::fail("Transition limit reached");
        if (auto error = Anim::File::transitionError(asset(),edge)) return Alpha::Engine::fail(error);
        return edit("Transition",[&](auto& a){a.transitions.push_back(edge);});
    }
    Status replaceTransition(unsigned index, Anim::Transition edge) {
        if (index>=asset().transitions.size()) return Alpha::Engine::fail("Select a transition");
        if (auto error = Anim::File::transitionError(asset(),edge)) return Alpha::Engine::fail(error);
        return edit("Edit transition",[&](auto& a){a.transitions[index]=edge;});
    }
    void select(Anim::Target target) {
        if (!(asset().duration(target) > 0)) return;
        branch = 0;
        rest = false;
        if (player.playing) player.play(target,pose,fade);
        else {
            player.target = target;
            seek(0);
        }
    }
    void play() {
        rest = false;
        if (!player.playing && player.time >= duration()) seek(0);
        player.playing = !player.playing;
    }
    void seek(float time) {
        physical.clear();
        player.time = std::clamp(time,0.f,duration());
        player.playing = false;
        player.transition = 0;
        update(0);
    }
    void update(float dt) {
        delta = {};
        if (rest) Anim::bind(asset(),pose);
        else if (machine && player.playing && dt > 0) {
            Anim::Controller controller{player};
            if (controller.update(asset(),dt,pose,inputs)) {
                if (controller.player.target != player.target) branch = 0;
                player = controller.player;
                delta = controller.delta;
                if (!player.playing && std::ranges::any_of(asset().transitions,[&](auto e){
                        return e.from == player.target && e.trigger == Anim::Trigger::Finished;
                    })) Anim::changeState(asset(),player,pose,inputs);
            } else player.playing = false;
        }
        else player.update(asset(),std::max(dt,0.f),pose,
                           asset().layers.empty() ? std::span<const float>{} : std::span<const float>{inputs});
        if (rest || (asset().feet.empty() && asset().bodies.empty())) return;
        physical.resize(asset().bodies.size());
        if (!Anim::physicalPose(asset(),pose,{},inputs,player.playing ? std::max(dt,0.f) : 0,
                                physical,ground)) player.playing=false;
    }
    float snap(float time) {
        return std::clamp(std::round(time * asset().fps) / asset().fps,0.f,duration());
    }
    const Asset::Track* track() {
        if (tree()) return nullptr;
        auto found = trackAt(clip(),bone,channel);
        return found == clip().tracks.end() ? nullptr : &*found;
    }
    const Anim::Key* key() {
        auto t = track();
        if (!t) return nullptr;
        auto i = std::ranges::lower_bound(t->keys, player.time - 1e-5f, {}, &Anim::Key::time);
        return i != t->keys.end() && std::abs(i->time-player.time) <= 1e-5f ? &*i : nullptr;
    }
    static void put(Asset::Clip& clip, unsigned index, Channel field, float time, float value) {
        auto it = trackAt(clip,index,field);
        if (it == clip.tracks.end()) {
            clip.tracks.push_back({index,field,{{time,value}}});
            return;
        }
        auto& keys = it->keys;
        auto k = std::ranges::lower_bound(keys,time-1e-5f,{},&Anim::Key::time);
        if (k != keys.end() && std::abs(k->time-time) <= 1e-5f) k->value = value;
        else keys.insert(k,{time,value});
    }
    Status set(float value) {
        if (tree() || rest) return Alpha::Engine::fail("Choose a clip before setting keys");
        return edit("Key", [&](Asset& data) { put(data.clips[player.target.index],bone,channel,player.time,value); });
    }
    Status changeKey(Anim::Key edited) {
        if (!key()) return Alpha::Engine::fail("Select a key");
        auto status = edit("Edit key", [&](Asset& data) {
            auto& keys = trackAt(data.clips[player.target.index],bone,channel)->keys;
            auto i = std::ranges::lower_bound(keys,player.time-1e-5f,{},&Anim::Key::time);
            *i = edited;
            std::ranges::sort(keys,{},&Anim::Key::time);
        });
        if (status) seek(edited.time);
        return status;
    }
    Status removeKey() {
        if (!key()) return Alpha::Engine::fail("Select a key");
        return edit("Delete key",[&](Asset& data) {
            auto& clip = data.clips[player.target.index];
            auto t = trackAt(clip,bone,channel);
            t->keys.erase(std::ranges::lower_bound(t->keys,player.time-1e-5f,{},&Anim::Key::time));
            if (t->keys.empty()) clip.tracks.erase(t);
        });
    }
    Status addBone(bool child) {
        auto status = edit("Add bone",[&](Asset& data) {
            Asset::Bone item{unique(data,"Bone",true)};
            if (child) {
                item.parent = int(bone);
                item.bind.position.x = data.bones[bone].length;
            }
            data.bones.push_back(std::move(item));
        });
        if (status) bone = unsigned(asset().bones.size()-1);
        return status;
    }
    Status removeBone() {
        auto used=[&](const auto& item){return item.bone==bone;};
        if (std::ranges::any_of(asset().layers,used) || std::ranges::any_of(asset().feet,used) ||
            std::ranges::any_of(asset().bodies,used))
            return Alpha::Engine::fail("Remove this bone's layer, foot or body first");
        if (asset().motionRoot == int(bone)) return Alpha::Engine::fail("Clear root motion before removing this bone");
        if (asset().bones.size() == 1 || std::ranges::any_of(asset().bones,[&](auto& b){return b.parent == int(bone);}))
            return Alpha::Engine::fail("Keep one bone and remove or reparent children first");
        return edit("Delete bone",[&](Asset& data) {
            if (data.motionRoot > int(bone)) --data.motionRoot;
            data.bones.erase(data.bones.begin()+bone);
            auto shift=[&](auto& list){ for (auto& item : list) if (item.bone>bone) --item.bone; };
            shift(data.layers);
            shift(data.feet);
            shift(data.bodies);
            for (auto& b : data.bones) if (b.parent > int(bone)) --b.parent;
            for (auto& c : data.clips) {
                std::erase_if(c.tracks,[&](auto& t){return t.bone == bone;});
                for (auto& t : c.tracks) if (t.bone > bone) --t.bone;
            }
        });
    }
    Status transfer(const Asset& source,unsigned clip,std::span<const Anim::BoneMap> map={},bool all=false) {
        if (clip>=source.clips.size()) return Alpha::Engine::fail("Select a source clip");
        const auto first=all ? 0u : clip;
        const auto end=all ? unsigned(source.clips.size()) : clip+1;
        const auto start=unsigned(asset().clips.size());
        if (start+end-first>Anim::File::maxClips) return Alpha::Engine::fail("Animation clip limit reached");
        std::vector<Asset::Clip> copies;
        copies.reserve(end-first);
        for (unsigned i=first;i<end;++i) {
            const auto& donor=source.clips[i];
            // Empty bind/rest clips are legitimate states, but dropping every
            // track from an animated clip must not silently create a rest pose.
            if (all && donor.tracks.empty()) copies.push_back(donor);
            else if (!Anim::retargetClip(source,i,asset(),copies.emplace_back(),map))
                return Alpha::Engine::fail("Cannot copy "+donor.name+". Check unmapped tracks and duplicate targets");
        }
        auto status=edit(all ? "Retarget all clips" : "Retarget clip",[&](Asset& a){
            a.clips.reserve(start+copies.size());
            for (unsigned i=first;i<end;++i) {
                auto& copy=copies[i-first];
                copy.name=unique(a,source.clips[i].name);
                a.clips.push_back(std::move(copy));
            }
        });
        if (status) select({start+clip-first});
        return status;
    }
    Status addClip(bool copy, std::optional<Anim::Transition> incoming={}) {
        if (copy && tree()) return Alpha::Engine::fail("Select a clip");
        return addState("New clip",incoming,[&](Asset& data,Anim::Target source){
            auto item = copy ? clip() : Asset::Clip{"Clip",data.duration(source),true,{}};
            item.name = unique(data,item.name);
            data.clips.push_back(std::move(item));
            return Anim::Target{unsigned(data.clips.size()-1)};
        });
    }
    Status addTree(std::optional<Anim::Transition> incoming={}) {
        return addState("New tree",incoming,[&](Asset& data,Anim::Target source){
            // A transition changes state without nesting the previous tree in the new one.
            const auto seed = incoming && source.tree ? Anim::Target{} : source;
            Asset::Blend item{unique(data,"Blend"),data.duration(source),0,{{0,seed}}};
            if (data.clips.size() > 1 || seed.tree) item.branches.push_back({1,{seed == Anim::Target{} ? 1u : 0u}});
            data.blends.push_back(std::move(item));
            return Anim::Target{unsigned(data.blends.size()-1),true};
        });
    }
    Status addBranch() {
        auto status = edit("Add input",[&](auto& a) {
            auto& list = a.blends[player.target.index].branches;
            list.push_back({list.back().threshold+1,{}});
        });
        if (status) branch = unsigned(blend().branches.size()-1);
        return status;
    }
    Status removeBranch() {
        return edit("Remove input",[&](auto& a) {
            auto& list = a.blends[player.target.index].branches;
            list.erase(list.begin()+branch);
        });
    }
    Status canRemoveTarget() const {
        auto target = player.target;
        for (const auto& layer : asset().layers)
            if (!target.tree && layer.clip==target.index) return Alpha::Engine::fail("Remove the layer first");
        for (auto& edge : asset().transitions)
            if (edge.from == target || edge.to == target) return Alpha::Engine::fail("Remove state transitions first");
        if (!tree() && asset().clips.size() == 1) return Alpha::Engine::fail("Keep at least one clip");
        for (auto& b : asset().blends)
            for (auto& child : b.branches)
                if (child.target == target) return Alpha::Engine::fail("Still used by " + b.name);
        return {};
    }
    Status removeTarget() {
        if (auto valid = canRemoveTarget(); !valid) return valid;
        auto target = player.target;
        auto result = edit("Remove motion",[&](Asset& data){
            if (!target.tree)
                for (auto& layer : data.layers) if (layer.clip>target.index) --layer.clip;
            for (auto& edge : data.transitions)
                for (auto* end : {&edge.from,&edge.to})
                    if (end->tree == target.tree && end->index > target.index) --end->index;
            if (tree()) data.blends.erase(data.blends.begin()+target.index);
            else data.clips.erase(data.clips.begin()+target.index);
            for (auto& b : data.blends)
                for (auto& child : b.branches)
                    if (child.target.tree == target.tree && child.target.index > target.index) --child.target.index;
        });
        if (result) select({});
        return result;
    }
};
}
