#pragma once
#include <Alpha/Engine/Authoring/CharacterLodBake.hpp>
#include <charconv>

namespace Alpha::Engine::Authoring {
struct AnimationHeader {
    static std::string number(float f) {
        char buf[48];
        auto end = std::to_chars(buf,buf + sizeof(buf),f,std::chars_format::scientific).ptr;
        return std::string(buf,end) + "f";
    }
    static std::string quote(std::string_view value) {
        std::string out = "\"";
        for (char c : value) {
            if (c == '"' || c == '\\') out.push_back('\\');
            out.push_back(c);
        }
        return out + "\"";
    }
    static void geometry(std::string& out, const Animation::Skin& skin, std::string source = {}) {
        auto n = [](auto value){ return std::to_string(value); };
        auto vec = [](auto v){ return "{"+number(v.x)+","+number(v.y)+","+number(v.z)+"}"; };
        out += "inline constexpr A::Joint joints[]{\n";
        for (auto& joint : skin.joints) {
            auto& m = joint.inverse;
            out += "{"+n(joint.bone)+",{"+vec(m.x)+","+vec(m.y)+","+vec(m.z)+","+vec(m.origin)+"}},\n";
        }
        if (!source.empty()) {
            out += "};\ninline constexpr A::Skin skin{joints,"+source+".weights,"+source+".vertices,"+source+".indices};\n";
            return;
        }
        out += "};\ninline constexpr A::Weights weights[]{\n";
        for (auto& weight : skin.weights) {
            auto j = weight.joints;
            auto w = weight.values;
            out += "{{"+n(j[0])+","+n(j[1])+","+n(j[2])+","+n(j[3])+"},{"+
                   number(w[0])+","+number(w[1])+","+number(w[2])+","+number(w[3])+"}},\n";
        }
        out += "};\ninline constexpr Alpha::Engine::ModelVertex vertices[]{\n";
        for (auto v : skin.vertices)
            out += "{"+number(v.x)+","+number(v.y)+","+number(v.z)+","+number(v.nx)+","+number(v.ny)+","+
                   number(v.nz)+","+number(v.u)+","+number(v.v)+"},\n";
        out += "};\ninline constexpr std::uint32_t indices[]{\n";
        unsigned i{};
        for (auto index : skin.indices) out += n(index)+(++i%24 ? "," : ",\n");
        out += "};\ninline constexpr A::Skin skin{joints,weights,vertices,indices};\n";
    }
    static std::string shaderPath(std::string_view id,unsigned part) {
        return "shaders/"+std::string(id)+"_skin"+(part ? std::to_string(part) : "")+".slang";
    }
    static void arrays(std::string& out, const Animation::Asset& a, std::string_view id,
                       std::span<const AnimationPart> parts, const Animation::Asset* original = nullptr,
                       std::span<const AnimationPart> originals = {}) {
        auto n = [](auto i){ return std::to_string(i); };
        auto v = [](auto p){ return "{"+number(p.x)+","+number(p.y)+","+number(p.z)+"}"; };
        out += "inline constexpr A::Rig::Bone bones[]{\n";
        for (auto& b : a.bones)
            out += "{"+quote(b.name)+","+n(b.parent)+",{"+v(b.bind.position)+","+v(b.bind.rotation)+","+
                   v(b.bind.scale)+"},"+number(b.length)+"},\n";
        out += "};\n";
        std::string clips;
        for (unsigned i = 0; i < a.clips.size(); ++i) {
            const auto& c = a.clips[i];
            std::string fields;
            unsigned source{};
            for (unsigned j = 0; j < c.tracks.size(); ++j) {
                auto& t = c.tracks[j];
                auto keys = "keys"+n(i)+"_"+n(j);
                if (original) {
                    // Reduction only removes tracks. Reference the retained
                    // curves in their original order instead of copying keys.
                    const auto& tracks = original->clips[i].tracks;
                    while (source < tracks.size() && (tracks[source].channel != t.channel ||
                           original->bones[tracks[source].bone].name != a.bones[t.bone].name)) ++source;
                    keys = "keys"+n(i)+"_"+n(source++);
                } else {
                    out += "inline constexpr A::Key "+keys+"[]{\n";
                    for (auto k : t.keys)
                        out += "{"+number(k.time)+","+number(k.value)+",A::Curve("+n(unsigned(k.curve))+"),"+
                               number(k.inSlope)+","+number(k.outSlope)+"},\n";
                    out += "};\n";
                }
                fields += "{"+n(t.bone)+",A::Channel("+n(unsigned(t.channel))+"),"+keys+"},\n";
            }
            auto tracks = fields.empty() ? "{}" : "tracks"+n(i);
            if (!fields.empty()) out += "inline constexpr A::Rig::Track "+tracks+"[]{\n"+fields+"};\n";
            clips += "{"+quote(c.name)+","+number(c.duration)+","+n(c.loop)+","+tracks+"},\n";
        }
        out += "inline constexpr A::Rig::Clip clips[]{\n"+clips+"};\n";
        std::string blends;
        for (unsigned i = 0; i < a.blends.size(); ++i) {
            auto& b = a.blends[i];
            out += "inline constexpr A::Branch inputs"+n(i)+"[]{\n";
            for (auto e : b.branches)
                out += "{"+number(e.threshold)+",{"+n(e.target.index)+","+n(e.target.tree)+"}},\n";
            out += "};\n";
            blends += "{"+quote(b.name)+","+number(b.duration)+","+number(b.value)+",inputs"+n(i)+"},\n";
        }
        if (!blends.empty()) out += "inline constexpr A::Rig::Blend blends[]{\n"+blends+"};\n";
        if (!a.transitions.empty()) {
            out += "inline constexpr A::Transition transitions[]{\n";
            auto target = [&](Animation::Target t) { return "{"+n(t.index)+","+n(t.tree)+"}"; };
            for (auto e : a.transitions)
                out += "{"+target(e.from)+","+target(e.to)+",A::Trigger("+n(unsigned(e.trigger))+"),"+
                    n(e.input)+","+number(e.threshold)+","+number(e.fade)+"},\n";
            out += "};\n";
        }
        if (!parts.empty()) {
            std::string slots;
            for (unsigned i=0;i<parts.size();++i) {
                if (i) out += "namespace Part"+n(i)+" {\n";
                const bool same = original && originals[i].indices.size() == parts[i].indices.size();
                geometry(out,parts[i].skin(),same ? "parts["+n(i)+"].skin" : "");
                const auto prefix=i ? "Part"+n(i)+"::" : std::string{};
                auto stream=[&](std::string name,const auto& values) {
                    if (values.empty()) return std::string("{}");
                    out+="inline constexpr unsigned "+name+"[]{";
                    for (auto value : values) out+=n(value)+",";
                    out+="};\n";
                    return prefix+name;
                };
                auto remap=stream("remap",parts[i].remap);
                auto bones=stream("sourceBones",parts[i].sourceBones);
                if (i) out += "}\n";
                slots += "{"+prefix+"skin,"+quote(shaderPath(id,i))+","+quote(parts[i].defaultMaterial);
                if (original) slots+=","+remap+","+bones;
                slots+="},\n";
            }
            out += "inline constexpr A::Part parts[]{\n"+slots+"};\n";
        }
        auto array = [&](const char* type,const char* key,const auto& items,auto values) -> std::string {
            if (items.empty()) return "{}";
            out+="inline constexpr A::"+std::string(type)+" "+key+"[]{\n";
            for (auto& item : items) out+="{"+n(item.bone)+","+values(item)+"},\n";
            out+="};\n";
            return key;
        };
        auto layers=array("Layer","layers",a.layers,[&](const auto& l) {
            return n(l.clip)+","+number(l.weight)+","+n(l.input)+","+n(l.additive)+","+n(l.children);
        });
        auto feet=array("Foot","feet",a.feet,[&](const auto& f) {
            return n(f.chain)+","+number(f.reach)+","+number(f.clearance)+","+number(f.weight)+","+n(f.input);
        });
        auto bodies=array("Body","bodies",a.bodies,[&](const auto& b) {
            return number(b.weight)+","+number(b.stiffness)+","+number(b.damping)+","+number(b.radius)+","+n(b.input);
        });
        out += "inline constexpr A::Rig rig{"+n(a.spatial)+","+n(a.fps)+",bones,clips,"+
               (blends.empty() ? "{}" : "blends")+","+(a.transitions.empty() ? "{}" : "transitions")+
               ","+n(a.motionRoot)+",{},"+layers+","+feet+","+bodies+"};\n";
    }
    static std::string encode(const Animation::Asset& a, std::string_view id,
                              std::span<const AnimationPart> parts = {}, std::string_view actorKey = {},
                              Animation::CharacterAtlas atlas = {}) {
        std::string out = "#pragma once\n";
        if (parts.empty()) out += "#include <Alpha/Engine/AnimationSkin.hpp>\n";
        else out += "// AlphaEngine character v1\n#include <Alpha/Engine/AnimationActor.hpp>\n";
        out += "namespace GameAnimations::Rig_";
        out += id;
        out += " {\nnamespace A = Alpha::Engine::Animation;\n";
        arrays(out,a,id,parts);
        if (!parts.empty()) {
            const auto key = quote(actorKey.empty() ? id : actorKey);
            auto reduced = CharacterLodBake::reduce(a,parts);
            const bool detail=!reduced.parts.empty() || atlas.material;
            if (detail) out += "#if ALPHA_HAS_CHARACTER_LOD\n";
            if (!reduced.parts.empty()) {
                out += "namespace Reduced {\n";
                arrays(out,reduced.asset,id,reduced.parts,&a,parts);
                out += "inline constexpr A::Character actor{"+key+",rig,parts};\n}\n";
            }
            if (atlas.material)
                out += "inline constexpr A::CharacterAtlas atlas{"+quote(atlas.material)+","+number(atlas.width)+
                       ","+number(atlas.height)+","+number(atlas.bottom)+"};\n";
            if (detail) {
                out += "inline constexpr A::Character actor{"+key+",rig,parts,"+
                       (reduced.parts.empty() ? "nullptr" : "&Reduced::actor")+
                       (atlas.material ? ",&atlas" : "")+"};\n#else\n";
            }
            out += "inline constexpr A::Character actor{"+key+",rig,parts};\n";
            if (detail) out += "#endif\n";
        }
        return out+"}\n";
    }
};
}
