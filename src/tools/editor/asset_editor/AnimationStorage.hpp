#pragma once
#include "AnimationDocument.hpp"
#include "AssetFingerprint.hpp"
#include "StudioFiles.hpp"
#include <Alpha/Engine/Authoring/AnimationImport.hpp>
#include <Alpha/Engine/SaveFile.hpp>
#include <filesystem>
#include <charconv>

namespace Editor {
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
    static void geometry(std::string& out, const Anim::Skin& skin) {
        auto n = [](auto value){ return std::to_string(value); };
        auto vec = [](auto v){ return "{"+number(v.x)+","+number(v.y)+","+number(v.z)+"}"; };
        out += "inline constexpr A::Joint joints[]{\n";
        for (auto& joint : skin.joints) {
            auto& m = joint.inverse;
            out += "{"+n(joint.bone)+",{"+vec(m.x)+","+vec(m.y)+","+vec(m.z)+","+vec(m.origin)+"}},\n";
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
    static std::string encode(const Anim::Asset& a, std::string_view id,
                              std::span<const Alpha::Engine::Authoring::AnimationPart> parts = {}) {
        auto n = [](auto i){ return std::to_string(i); };
        auto v = [](auto p){ return "{"+number(p.x)+","+number(p.y)+","+number(p.z)+"}"; };
        std::string out = "#pragma once\n";
        if (parts.empty()) out += "#include <Alpha/Engine/AnimationSkin.hpp>\n";
        else out += "// AlphaEngine character v1\n#include <Alpha/Engine/AnimationActor.hpp>\n";
        out += "namespace GameAnimations::Rig_";
        out += id;
        out += " {\nnamespace A = Alpha::Engine::Animation;\ninline constexpr A::Rig::Bone bones[]{\n";
        for (auto& b : a.bones)
            out += "{"+quote(b.name)+","+n(b.parent)+",{"+v(b.bind.position)+","+v(b.bind.rotation)+","+
                   v(b.bind.scale)+"},"+number(b.length)+"},\n";
        out += "};\n";
        std::string clips;
        for (unsigned i = 0; i < a.clips.size(); ++i) {
            const auto& c = a.clips[i];
            std::string fields;
            for (unsigned j = 0; j < c.tracks.size(); ++j) {
                auto& t = c.tracks[j];
                auto keys = "keys"+n(i)+"_"+n(j);
                out += "inline constexpr A::Key "+keys+"[]{\n";
                for (auto k : t.keys)
                    out += "{"+number(k.time)+","+number(k.value)+",A::Curve("+n(unsigned(k.curve))+"),"+
                           number(k.inSlope)+","+number(k.outSlope)+"},\n";
                out += "};\n";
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
            auto target = [&](Anim::Target t) { return "{"+n(t.index)+","+n(t.tree)+"}"; };
            for (auto e : a.transitions)
                out += "{"+target(e.from)+","+target(e.to)+",A::Trigger("+n(unsigned(e.trigger))+"),"+
                    n(e.input)+","+number(e.threshold)+","+number(e.fade)+"},\n";
            out += "};\n";
        }
        if (!parts.empty()) {
            std::string slots;
            for (unsigned i=0;i<parts.size();++i) {
                if (i) out += "namespace Part"+n(i)+" {\n";
                geometry(out,parts[i].skin());
                if (i) out += "}\n";
                slots += "{"+(i ? "Part"+n(i)+"::" : std::string{})+"skin,"+quote(shaderPath(id,i))+"},\n";
            }
            out += "inline constexpr A::Part parts[]{\n"+slots+"};\n";
        }
        out += "inline constexpr A::Rig rig{"+n(a.spatial)+","+n(a.fps)+",bones,clips,"+
               (blends.empty() ? "{}" : "blends")+","+(a.transitions.empty() ? "{}" : "transitions")+
               ","+n(a.motionRoot)+"};\n";
        if (!parts.empty()) out += "inline constexpr A::Character actor{"+quote(id)+",rig,parts};\n";
        return out+"}\n";
    }
};

class AnimationStorage {
    using Path = std::filesystem::path;
    using Status = Alpha::Engine::Status;
    Path root_, path_;
    std::string original_;
    static Status ensure(const Path& root, const Path& folder) {
        std::error_code ec;
        Path current = root;
        for (const auto& part : folder) {
            current /= part;
            if ((!std::filesystem::create_directory(current,ec) && ec) ||
                !std::filesystem::is_directory(std::filesystem::symlink_status(current,ec)) || ec)
                return Alpha::Engine::fail("Cannot use animation directory");
        }
        return {};
    }
    static bool valid(const std::string& name) {
        return !name.empty() && name.size() <= 96 && name.find_first_of("/\\:*?\"<>|") == name.npos &&
               name.front() != '.' && name.back() != '.' && name.back() != ' ' &&
               std::ranges::none_of(name, [](unsigned char c){return c < 32;});
    }
  public:
    explicit AnimationStorage(Path root = {}) : root_(std::move(root)) {}
    std::vector<std::string> sources() const {
        std::vector<std::string> result;
        for (auto folder : {"animation-sources","assets"}) {
            const auto dir = root_/folder;
            std::error_code error;
            if (std::filesystem::is_symlink(dir,error) || error) continue;
            for (std::filesystem::recursive_directory_iterator it(dir,std::filesystem::directory_options::skip_permission_denied,error),end;
                 it!=end && !error; it.increment(error)) {
                if (!it->is_regular_file(error) || it->is_symlink(error) ||
                    !Alpha::Engine::Authoring::AnimationImport::accepts(it->path())) continue;
                auto bytes = it->path().lexically_relative(root_).generic_u8string();
                result.emplace_back(bytes.begin(),bytes.end());
            }
        }
        std::ranges::sort(result);
        return result;
    }
    Alpha::Engine::Result<Alpha::Engine::Authoring::AnimationSource> model(std::string_view key, unsigned fps) const {
        return Alpha::Engine::Authoring::AnimationImport::model(root_,key,fps);
    }
    const Path& path() const { return path_; }
    static bool matches(const Path& p) { return p.filename().u8string().ends_with(u8".anim.json"); }
    std::string name() const {
        auto utf8 = path_.stem().stem().u8string();
        return std::string(utf8.begin(),utf8.end());
    }
    Path file(const std::string& name) const {
        if (!valid(name)) return {};
        auto bytes = name+".anim.json";
        return root_/"assets/animations"/std::u8string(bytes.begin(),bytes.end());
    }
    Status load(const Path& path, AnimationDocument& document) {
        using namespace Alpha::Engine;
        if (!matches(path)) return fail("Select an .anim.json asset");
        auto relative = path.lexically_relative(root_/"assets");
        if (relative.empty()) return fail("Select a project asset");
        auto source = root_/"assets";
        std::error_code ec;
        if (std::filesystem::is_symlink(source,ec) || ec) return fail("Expected a local asset directory");
        for (const auto& part : relative) {
            source /= part;
            if (part == ".." || std::filesystem::is_symlink(source,ec) || ec) return fail("Cannot open animation asset");
        }
        if (std::filesystem::file_size(path,ec) > 16*1024*1024 || ec) return fail("Missing or oversized animation file");
        auto bytes = readDocumentFile(path);
        if (!bytes) return fail(bytes.error());
        auto parsed = Anim::File::decode(*bytes);
        if (!parsed) return fail(parsed.error());
        document.install(std::move(*parsed));
        path_ = path;
        original_ = std::move(*bytes);
        return {};
    }
    Status save(AnimationDocument& document, const std::string& name, bool copy = false) {
        using namespace Alpha::Engine;
        auto target = copy || path_.empty() ? file(name) : path_;
        if (target.empty()) return fail("Enter a file name without a path or extension");
        auto bytes = Anim::File::encode(document.asset());
        if (!bytes) return fail(bytes.error());
        if (target == path_) {
            std::error_code ec;
            auto current = readDocumentFile(path_);
            if (!current || *current != original_ || std::filesystem::is_symlink(path_,ec) || ec)
                return fail("File changed outside the editor. Use Save As");
            if (auto status = writeDocumentFile(path_,*bytes); !status) return status;
        } else {
            if (auto status = ensure(root_,"assets/animations"); !status) return status;
            if (auto status = createDocumentFile(target,*bytes); !status) return status;
        }
        path_ = target;
        original_ = std::move(*bytes);
        document.saved();
        return {};
    }
    Status header(const Anim::Asset& asset, const std::string& name, StudioFiles* files = nullptr,
                  bool refresh = false) const {
        using namespace Alpha::Engine;
        if (!valid(name) || name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") != name.npos)
            return fail("For C++ export use letters A-Z, digits or underscores");
        if (auto s = Anim::File::validate(asset); !s) return s;
        if (auto s = ensure(root_,"src/animations"); !s) return s;
        std::vector<ProjectChange> outputs;
        auto add = [&](Path path,std::string content) {
            auto& change = outputs.emplace_back();
            change.path = std::move(path);
            change.after = std::move(content);
            change.kind = ProjectChange::Kind::Create;
        };
        auto header = root_/"src/animations"/(name+".hpp");
        if (asset.skinSource.empty()) add(header,AnimationHeader::encode(asset,name));
        else {
            auto source = Authoring::AnimationImport::rebind(root_,asset);
            if (!source) return fail(source.error());
            if (auto s = ensure(root_,"assets/shaders"); !s) return s;
            add(header,AnimationHeader::encode(asset,name,source->parts));
            for (unsigned i=0;i<source->parts.size();++i)
                add(root_/"assets"/AnimationHeader::shaderPath(name,i),
                    Authoring::AnimationImport::shader(unsigned(source->skin(i).joints.size())));
        }
        if (!asset.skinSource.empty()) {
            // Replace only files produced by this exporter that are still byte-for-byte intact.
            constexpr std::string_view marker = "// AlphaEngine character digest ";
            for (auto& change : outputs) {
                change.after += std::string(marker)+AssetFingerprint::hash(change.after)+"\n";
                if (!refresh || !ProjectChanges::inside(root_,change.path)) continue;
                auto old = readDocumentFile(change.path);
                if (!old) return fail(old.error());
                auto normalized = ProjectChanges::normalized(*old);
                auto pos = normalized.rfind(marker);
                if (pos==normalized.npos || normalized.substr(pos+marker.size())!=
                        AssetFingerprint::hash(std::string_view(normalized).substr(0,pos))+"\n")
                    return fail("Generated file was edited. Export a new animation name");
                change.kind=ProjectChange::Kind::Edit;
                change.before=std::move(*old);
            }
            std::erase_if(outputs,[](const auto& change){return change.before==change.after;});
            if (outputs.empty()) return {};
        }
        return files ? files->commit(root_,outputs) : ProjectChanges::commit(root_,outputs);
    }
};
}
