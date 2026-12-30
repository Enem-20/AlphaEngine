#pragma once

#include <Alpha/Engine/Animation.hpp>
#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Json/Json.hpp>
#include <array>
#include <set>

namespace Alpha::Engine::Animation {
template<class T> using Items = std::vector<T>;
using Asset = Library<std::string, Items>;
inline constexpr std::string_view channels[]{
    "Position X", "Position Y", "Position Z", "Rotation X", "Rotation Y", "Rotation Z", "Scale X", "Scale Y", "Scale Z"
};
inline constexpr std::string_view curves[]{"Step", "Linear", "Smooth", "Hermite"};

class File {
    using Value = Json::Value;
    using Object = Json::Object;
    using Array = Json::Array;
    static const Value& get(const Value& owner, const char* key) {
        static const Value missing;
        auto p = owner.find(key);
        return p ? *p : missing;
    }
    static bool real(const Value& v, float& result) {
        if (auto n = v.getIf<double>()) result = float(*n);
        else if (auto i = v.getIf<std::int64_t>()) result = float(*i);
        else return false;
        return number(result);
    }
    static bool number(float value) { return std::isfinite(value) && std::abs(value) <= 1e6f; }
    static bool text(const Value& v, std::string& result) {
        auto p = v.getIf<std::string>();
        if (!p || p->size() > 128) return false;
        result = *p;
        return true;
    }
    static bool flag(const Value& v, bool& result) {
        auto p = v.getIf<bool>();
        if (p) result = *p;
        return p;
    }
    static bool name(std::set<std::string_view>& names, const std::string& s) {
        return !s.empty() && s.size() <= 128 && s.front() != ' ' && s.back() != ' ' &&
               std::ranges::none_of(s, [](unsigned char c) { return c < 32; }) && names.insert(s).second;
    }
    static bool duration(float t) { return t >= .001f && t <= 3600.f; }
    static bool integer(const Value& v,int& result) {
        auto n=v.getIf<std::int64_t>();
        if (!n || *n < -1 || *n > 256) return false;
        result=int(*n);
        return true;
    }
    static Status checkEffects(const Asset& asset) {
        auto valid = [&](const auto& item) {
            return item.bone<asset.bones.size() && item.weight>=0 && item.weight<=1 &&
                   item.input>=-1 && item.input<4;
        };
        if (asset.layers.size()>maxLayers || asset.feet.size()>maxFeet || asset.bodies.size()>maxBones)
            return fail("Too many animation layers, feet or bodies");
        for (auto& item : asset.layers)
            if (!valid(item) || item.clip>=asset.clips.size()) return fail("Invalid layer clip, weight or input");
        std::set<unsigned> tips;
        for (auto& foot : asset.feet)
            if (!valid(foot) || !tips.insert(foot.bone).second || !foot.chain || foot.chain>16 ||
                !(foot.reach>0 && foot.reach<=10000) || !(foot.clearance>=0 && foot.clearance<=foot.reach))
                return fail("Each foot needs a unique tip, 1-16 joints and clearance within reach");
        int previous=-1;
        for (auto& body : asset.bodies) {
            if (!valid(body) || int(body.bone)<=previous || !(body.stiffness>=0 && body.stiffness<=1000) ||
                !(body.damping>=0 && body.damping<=100) || !(body.radius>=0 && body.radius<=1000))
                return fail("Check physical bones, parent-first order, stiffness, damping and radius");
            previous=int(body.bone);
        }
        return {};
    }
    static bool readEffects(Asset& asset, const Value& doc) {
        auto read = [&](const char* key,auto& list,unsigned limit,auto fields) {
            auto* entry=doc.find(key);
            if (!entry) return true;
            auto* array=entry->getIf<Array>();
            if (!array || array->size()>limit) return false;
            for (const auto& v : *array) {
                auto& item=list.emplace_back();
                std::string bone;
                if (!text(get(v,"bone"),bone) || asset.bone(bone)<0 ||
                    !integer(get(v,"input"),item.input) || !real(get(v,"weight"),item.weight) ||
                    !fields(item,v)) return false;
                item.bone=unsigned(asset.bone(bone));
            }
            return true;
        };
        return read("layers",asset.layers,maxLayers,[&](Layer& item,const Value& v) {
            std::string name;
            Target target;
            if (!text(get(v,"clip"),name) || !asset.find(name,target) || target.tree ||
                !flag(get(v,"additive"),item.additive) || !flag(get(v,"children"),item.children)) return false;
            item.clip=target.index;
            return true;
        }) && read("feet",asset.feet,maxFeet,[](Foot& item,const Value& v) {
            int chain;
            if (!integer(get(v,"chain"),chain) || chain<1 || !real(get(v,"reach"),item.reach) ||
                !real(get(v,"clearance"),item.clearance)) return false;
            item.chain=unsigned(chain);
            return true;
        }) && read("bodies",asset.bodies,maxBones,[](Body& item,const Value& v) {
            return real(get(v,"stiffness"),item.stiffness) && real(get(v,"damping"),item.damping) &&
                   real(get(v,"radius"),item.radius);
        });
    }
    static bool readTrack(const Asset& asset, const Value& v, Asset::Track& track, std::size_t& count) {
        std::string bone, channel;
        auto keys = get(v,"keys").getIf<Array>();
        if (!text(get(v,"bone"),bone) || !text(get(v,"channel"),channel) || !keys ||
            (count += keys->size()) > maxKeys) return false;
        int index = asset.bone(bone);
        auto field = std::ranges::find(channels, channel);
        if (index < 0 || field == std::end(channels)) return false;
        track.bone = unsigned(index);
        track.channel = Channel(field - channels);
        track.keys.reserve(keys->size());
        for (auto& frame : *keys) {
            auto k = frame.getIf<Array>();
            auto& key = track.keys.emplace_back();
            std::string curve;
            if (!k || k->size() != 5 || !real((*k)[0],key.time) || !real((*k)[1],key.value) ||
                !text((*k)[2],curve) || !real((*k)[3],key.inSlope) || !real((*k)[4],key.outSlope)) return false;
            auto type = std::ranges::find(curves, curve);
            if (type == std::end(curves)) return false;
            key.curve = Curve(type - curves);
        }
        return true;
    }

  public:
    static constexpr unsigned maxBones = 256, maxClips = 128, maxBlends = 32, maxKeys = 65536;
    static constexpr unsigned maxTransitions = 256, maxInputs = 32, maxLayers = 32, maxFeet = 16;

    static bool canAddTransition(const Asset& asset) noexcept {
        return asset.transitions.size() < maxTransitions;
    }
    // A null result means the candidate is valid. The editor can test individual
    // targets without allocating an error string or copying the animation.
    static const char* transitionError(const Asset& asset, const Transition& edge) noexcept {
        if (!asset.duration(edge.from) || !asset.duration(edge.to) || edge.from == edge.to)
            return "Select two different animation states";
        if (edge.input >= maxInputs || edge.trigger > Trigger::Finished || !number(edge.threshold) ||
            !(edge.fade >= 0 && edge.fade <= 30)) return "Invalid transition condition or fade";
        if (edge.trigger == Trigger::Finished && (edge.from.tree || asset.clips[edge.from.index].loop))
            return "Finished requires a non-looping source clip";
        return nullptr;
    }

    static Status validate(const Asset& asset) {
        if (asset.bones.empty() || asset.bones.size() > maxBones || asset.clips.empty() ||
            asset.clips.size() > maxClips || asset.blends.size() > maxBlends ||
            asset.fps < 1 || asset.fps > 240) return fail("Expected bones, clips and a frame rate of 1 to 240");
        std::set<std::string_view> names;
        for (unsigned i = 0; i < asset.bones.size(); ++i) {
            auto& bone = asset.bones[i];
            if (!name(names, bone.name)) return fail("Each bone needs a unique name");
            if (bone.parent < -1 || bone.parent >= int(i)) return fail("Choose an earlier bone as parent");
            if (!(bone.length > 0 && bone.length <= 10000)) return fail("Invalid bone length");
            auto pose = bone.bind;
            for (unsigned j = 0; j < std::size(channels); ++j)
                if (!number(component(pose, Channel(j)))) return fail("Invalid bind transform");
        }
        names.clear();
        unsigned total{};
        for (const auto& clip : asset.clips) {
            if (!name(names, clip.name)) return fail("Each clip needs a unique name");
            if (!duration(clip.duration)) return fail("Clip duration must be between 0.001 and 3600 seconds");
            std::set<std::pair<unsigned, Channel>> fields;
            for (const auto& track : clip.tracks) {
                if (track.bone >= asset.bones.size() || unsigned(track.channel) >= std::size(channels) ||
                    !fields.emplace(track.bone, track.channel).second || track.keys.empty())
                    return fail("Each track needs a unique bone and channel, and at least one key");
                float previous = -1;
                for (const auto& k : track.keys) {
                    if (++total > maxKeys) return fail("Animation key limit reached");
                    if (!(k.time >= 0 && k.time <= clip.duration && k.time > previous))
                        return fail("Keys must be ordered, unique and within clip duration");
                    if (unsigned(k.curve) >= std::size(curves) || !number(k.value) || !number(k.inSlope) ||
                        !number(k.outSlope)) return fail("Invalid key or tangent");
                    previous = k.time;
                }
            }
        }
        unsigned depth[maxBlends]{};
        for (unsigned i = 0; i < asset.blends.size(); ++i) {
            const auto& blend = asset.blends[i];
            if (!name(names, blend.name)) return fail("Use a unique clip or tree name");
            if (!duration(blend.duration) || !number(blend.value) || blend.branches.empty() ||
                blend.branches.size() > 64) return fail("Check blend duration, parameter and inputs");
            float previous = -2e6f;
            depth[i] = 1;
            for (const auto& branch : blend.branches) {
                const auto target = branch.target;
                if (target.index >= (target.tree ? i : asset.clips.size()))
                    return fail("Blend input must be a clip or an earlier tree");
                if (target.tree) depth[i] = std::max(depth[i], depth[target.index] + 1);
                if (!number(branch.threshold) || branch.threshold <= previous)
                    return fail("Blend thresholds must be unique and increasing");
                previous = branch.threshold;
            }
            if (depth[i] > 8) return fail("Blend tree depth exceeds eight levels");
        }
        if (asset.motionRoot < -1 || asset.motionRoot >= int(asset.bones.size()))
            return fail("Select a valid root motion bone");
        if (asset.skinSource.size() > 1024) return fail("Animation source path too long");
        if (asset.transitions.size() > maxTransitions) return fail("Too many transitions");
        for (const auto& edge : asset.transitions)
            if (auto error = transitionError(asset,edge)) return fail(error);
        return checkEffects(asset);
    }

    static Result<Asset> decode(std::string_view bytes) {
        if (bytes.size() > 16 * 1024 * 1024) return fail("Animation file exceeds 16 MiB");
        auto doc = Json::Codec{}.parse(bytes);
        if (!doc) return fail(doc.error());
        auto bones = get(*doc,"bones").getIf<Array>();
        auto clips = get(*doc,"clips").getIf<Array>();
        auto blends = get(*doc,"blends").getIf<Array>();
        Asset asset;
        float fps{};
        if (get(*doc,"version") != Value(1) || !bones || !clips || !blends ||
            bones->size() > maxBones || clips->size() > maxClips || blends->size() > maxBlends ||
            !flag(get(*doc,"spatial"),asset.spatial) || !real(get(*doc,"fps"),fps) ||
            fps < 1 || fps > 240 || float(unsigned(fps)) != fps) return fail("Invalid animation header");
        asset.fps = unsigned(fps);
        for (auto& v : *bones) {
            Asset::Bone bone;
            std::string parent;
            auto rest = get(v,"bind").getIf<Array>();
            if (!text(get(v,"name"),bone.name) || !text(get(v,"parent"),parent) ||
                !real(get(v,"length"),bone.length) || !rest || rest->size() != std::size(channels))
                return fail("Invalid animation bone");
            if (!parent.empty() && (bone.parent = asset.bone(parent)) < 0)
                return fail("Unknown parent bone: " + parent);
            for (unsigned i = 0; i < rest->size(); ++i)
                if (!real((*rest)[i],component(bone.bind,Channel(i)))) return fail("Invalid bind pose");
            asset.bones.push_back(std::move(bone));
        }
        std::size_t count{};
        for (auto& v : *clips) {
            auto& clip = asset.clips.emplace_back();
            auto tracks = get(v,"tracks").getIf<Array>();
            if (!tracks || tracks->size() > asset.bones.size() * std::size(channels) ||
                !text(get(v,"name"),clip.name) || !real(get(v,"duration"),clip.duration) ||
                !flag(get(v,"loop"),clip.loop)) return fail("Invalid animation clip");
            for (const auto& track : *tracks)
                if (!readTrack(asset,track,clip.tracks.emplace_back(),count))
                    return fail("Invalid track in clip " + clip.name);
        }
        for (auto& v : *blends) {
            Asset::Blend blend;
            auto branches = get(v,"inputs").getIf<Array>();
            if (!branches || branches->size() > 64 || !text(get(v,"name"),blend.name) ||
                !real(get(v,"duration"),blend.duration) || !real(get(v,"value"),blend.value))
                return fail("Invalid blend tree");
            for (const auto& item : *branches) {
                auto& input = blend.branches.emplace_back();
                std::string source;
                if (!real(get(item,"threshold"),input.threshold) || !text(get(item,"source"),source) ||
                    !asset.find(source,input.target)) return fail("Invalid blend source: " + source);
            }
            asset.blends.push_back(std::move(blend));
        }
        if (auto root = doc->find("motionRoot")) {
            std::string id;
            if (!text(*root,id) || (asset.motionRoot = asset.bone(id)) < 0)
                return fail("Unknown root motion bone");
        }
        if (auto entry = doc->find("skinSource")) {
            auto path = entry->getIf<std::string>();
            if (!path) return fail("Invalid skin source");
            asset.skinSource = *path;
        }
        if (auto edges = doc->find("transitions")) {
            const auto* list = edges->getIf<Array>();
            if (!list || list->size() > maxTransitions) return fail("Invalid transitions");
            for (auto& value : *list) {
                std::string from,to,trigger;
                auto input = get(value,"input").getIf<std::int64_t>();
                Transition t;
                if (!input || *input < 0 || *input >= maxInputs || !text(get(value,"from"),from) ||
                    !text(get(value,"to"),to) || !text(get(value,"trigger"),trigger) ||
                    !asset.find(from,t.from) || !asset.find(to,t.to) ||
                    !real(get(value,"threshold"),t.threshold) || !real(get(value,"fade"),t.fade))
                    return fail("Invalid animation transition");
                if (trigger == "above") t.trigger = Trigger::Above;
                else if (trigger == "below") t.trigger = Trigger::Below;
                else if (trigger == "finished") t.trigger = Trigger::Finished;
                else return fail("Unknown animation trigger");
                t.input = unsigned(*input);
                asset.transitions.push_back(t);
            }
        }
        if (!readEffects(asset,*doc)) return fail("Invalid animation layer, foot or body");
        if (auto status = validate(asset); !status) return fail(status.error());
        return asset;
    }

    static Result<std::string> encode(const Asset& asset) {
        if (auto status = validate(asset); !status) return fail(status.error());
        Array bones, clips, blends;
        for (const auto& bone : asset.bones) {
            Array bind;
            auto pose = bone.bind;
            for (unsigned i = 0; i < std::size(channels); ++i) bind.emplace_back(component(pose,Channel(i)));
            bones.emplace_back(Object{{"name",bone.name},{"parent",bone.parent < 0 ? "" : asset.bones[bone.parent].name},
                                      {"length",bone.length},{"bind",std::move(bind)}});
        }
        for (const auto& clip : asset.clips) {
            Array tracks;
            for (const auto& track : clip.tracks) {
                Array keys;
                for (const auto& key : track.keys)
                    keys.emplace_back(Array{key.time,key.value,std::string(curves[unsigned(key.curve)]),key.inSlope,key.outSlope});
                tracks.emplace_back(Object{{"bone",asset.bones[track.bone].name},
                                           {"channel",std::string(channels[unsigned(track.channel)])},{"keys",std::move(keys)}});
            }
            clips.emplace_back(Object{{"name",clip.name},{"duration",clip.duration},{"loop",clip.loop},{"tracks",std::move(tracks)}});
        }
        for (const auto& blend : asset.blends) {
            Array inputs;
            for (const auto& branch : blend.branches) {
                const auto t = branch.target;
                inputs.emplace_back(Object{{"threshold",branch.threshold},
                                           {"source",t.tree ? asset.blends[t.index].name : asset.clips[t.index].name}});
            }
            blends.emplace_back(Object{{"name",blend.name},{"duration",blend.duration},
                                       {"value",blend.value},{"inputs",std::move(inputs)}});
        }
        auto id = [&](Target t) -> const std::string& {
            return t.tree ? asset.blends[t.index].name : asset.clips[t.index].name;
        };
        Object data{{"version",1},{"fps",asset.fps},{"spatial",asset.spatial},
                    {"bones",std::move(bones)},{"clips",std::move(clips)},{"blends",std::move(blends)}};
        if (asset.motionRoot >= 0) data.emplace("motionRoot",asset.bones[asset.motionRoot].name);
        if (!asset.skinSource.empty()) data.emplace("skinSource",asset.skinSource);
        if (!asset.transitions.empty()) {
            Array transitions;
            for (const auto& e : asset.transitions)
                transitions.emplace_back(Object{{"from",id(e.from)},{"to",id(e.to)},{"input",e.input},
                    {"trigger",e.trigger == Trigger::Above ? "above" : e.trigger == Trigger::Below ? "below" : "finished"},
                    {"threshold",e.threshold},{"fade",e.fade}});
            data.emplace("transitions",std::move(transitions));
        }
        auto save = [&](const char* key,const auto& list,auto fields) {
            if (list.empty()) return;
            Array entries;
            for (auto& item : list) {
                auto values=fields(item);
                values.emplace("bone",asset.bones[item.bone].name);
                values.emplace("weight",item.weight);
                values.emplace("input",item.input);
                entries.emplace_back(std::move(values));
            }
            data.emplace(key,std::move(entries));
        };
        save("layers",asset.layers,[&](const Layer& l) {
            return Object{{"clip",asset.clips[l.clip].name},{"additive",l.additive},{"children",l.children}};
        });
        save("feet",asset.feet,[](const Foot& f) {
            return Object{{"chain",f.chain},{"reach",f.reach},{"clearance",f.clearance}};
        });
        save("bodies",asset.bodies,[](const Body& b) {
            return Object{{"stiffness",b.stiffness},{"damping",b.damping},{"radius",b.radius}};
        });
        return Json::Codec{}.serialize(data);
    }
    static Result<Asset> load(auto& game, const std::string& path) {
        auto source = game.resources().readResource(path);
        if (!source) return fail(source.error());
        return decode(source->bytes);
    }
};
}
