#pragma once
#include "AnimationDocument.hpp"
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
    static std::string encode(const Anim::Asset& a, std::string_view id) {
        auto n = [](auto i){ return std::to_string(i); };
        auto v = [](auto p){ return "{"+number(p.x)+","+number(p.y)+","+number(p.z)+"}"; };
        std::string out = "#pragma once\n#include <Alpha/Engine/Animation.hpp>\nnamespace GameAnimations::Rig_";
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
        return out+"inline constexpr A::Rig rig{"+n(a.spatial)+","+n(a.fps)+",bones,clips,"+
               (blends.empty() ? "{}" : "blends")+"};\n}\n";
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
    Status header(const Anim::Asset& asset, const std::string& name) const {
        using namespace Alpha::Engine;
        if (!valid(name) || name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") != name.npos)
            return fail("For C++ export use letters A-Z, digits or underscores");
        if (auto s = Anim::File::validate(asset); !s) return s;
        if (auto s = ensure(root_,"src/animations"); !s) return s;
        auto bytes = AnimationHeader::encode(asset,name);
        return createDocumentFile(root_/"src/animations"/(name+".hpp"),bytes);
    }
};
}
