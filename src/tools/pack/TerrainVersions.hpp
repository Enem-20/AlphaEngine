#pragma once
#include <set>
#include <Alpha/Contracts/IO.hpp>
#include "Pack.hpp"

namespace pack {
// Only immutable editor generations are eligible. Keep all files of a
// referenced version, including LODs, and never remove anything from disk.
class TerrainVersions {
    static constexpr View directory = "models/terrain/";
    using Keys = std::set<std::string,std::less<>>;
    Keys owners_, versions_, active_, excluded_;
    std::uintmax_t budget_ = 64u << 20;

    static bool hex(View text) {
        return text.size()==16 && text.find_first_not_of("0123456789abcdef")==View::npos;
    }
    static bool generation(View text) {
        return text.size()==33 && text[16]=='_' && hex(text.substr(0,16)) && hex(text.substr(17));
    }
    static std::string owner(View document) {
        std::uint64_t id=14695981039346656037ull;
        for (unsigned char c:document) id=(id^c)*1099511628211ull;
        std::string key(16,'0');
        for (unsigned i=0;i<16;++i) key[15-i]="0123456789abcdef"[(id>>(4*i))&15];
        return key;
    }
    static bool mesh(View name) {
        if (!name.ends_with(".amesh")) return false;
        name.remove_suffix(6);
        if (name.ends_with("_m") || name.ends_with("_d")) name.remove_suffix(2);
        for (unsigned axis=0;axis<2;++axis) {
            auto sep=name.find_first_not_of("0123456789");
            if (!sep || sep>3 || name[sep]!='_') return false;
            name.remove_prefix(sep+1);
        }
        for (auto kind:{"ground"sv,"grass"sv,"trees"sv})
            if (name.starts_with(kind)) {
                name.remove_prefix(kind.size());
                return !name.empty() && name.size()<=2 && name.find_first_not_of("0123456789")==View::npos;
            }
        return false;
    }

    bool inspect(const fs::path& path,bool source) {
        std::error_code ec;
        auto bytes=fs::file_size(path,ec);
        if (ec || bytes>budget_ || bytes>(8u<<20)) return false;
        budget_-=bytes;
        Alpha::IO::InputFile stream(path,Alpha::IO::binary);
        std::string data(bytes,'\0');
        if (!stream.read(data.data(),std::size_t(bytes))) return false;
        // Escaped or computed references cannot be proven dead. Fall back
        // to including all versions. JSON written by the editor is UTF-8.
        if (data.contains("\\u00") || (source && data.contains("\\x"))) return false;
        for (View text=data;;) {
            auto pos=text.find("terrain/");
            if (pos==View::npos) break;
            text.remove_prefix(pos+8);
            if (source && !generation(text.substr(0,33))) return false;
        }
        // Recognise literals including models assembled from a directory and
        // a separate filename, as well as paths embedded in world manifests.
        for (std::size_t pos=data.find('_',16);pos!=std::string::npos;pos=data.find('_',pos+1)) {
            auto key=View(data).substr(pos-16,33);
            if (versions_.contains(key)) active_.emplace(key);
        }
        return true;
    }
    bool scan(const fs::path& base,bool source) {
        std::error_code ec;
        if (!fs::exists(base,ec)) return !ec;
        if (fs::is_symlink(base,ec) || ec) return false;
        fs::recursive_directory_iterator it(base,ec),end;
        for (;!ec && it!=end;it.increment(ec)) {
            if (it->is_symlink(ec) || ec) return false;
            const auto& path=it->path();
            if (utf8(path.filename()).starts_with('.')) { it.disable_recursion_pending(); continue; }
            if (!it->is_regular_file(ec)) continue;
            const auto ext=lower(utf8(path.extension()));
            if (ext==".amesh" || ext==".fbx" || ext==".obj" || imageFile(ext) ||
                ext==".wav" || ext==".ogg" || ext==".ttf") continue;
            if (!source && utf8(path.filename()).ends_with(".terrain.json"))
                owners_.insert(owner("assets/"+utf8(path.lexically_relative(base))));
            if (!inspect(path,source || ext==".lua")) return false;
        }
        return !ec;
    }
public:
    TerrainVersions(const fs::path& assets,const fs::path& project) {
        if (project.empty()) return;
        std::error_code ec;
        if (fs::exists(assets/"terrain.keep",ec) || ec) return;
        const auto base=assets/"models"/"terrain";
        if (fs::is_symlink(assets,ec) || ec || fs::is_symlink(assets/"models",ec) || ec ||
            fs::is_symlink(base,ec) || ec) return;
        fs::directory_iterator it(base,ec),end;
        for (;!ec && it!=end;it.increment(ec)) {
            auto name=utf8(it->path().filename());
            if (generation(name)) versions_.insert(name);
        }
        if (ec || versions_.size()<2 || !scan(assets,false)) return;
        for (auto dir:{"src","include","scripts"})
            if (!scan(project/dir,true)) return;
        Keys referenced;
        for (auto& key:active_) referenced.insert(key.substr(0,16));
        for (auto& key:versions_) {
            auto id=key.substr(0,16);
            if (owners_.contains(id) && referenced.contains(id) && !active_.contains(key)) excluded_.insert(key);
        }
    }
    bool skip(View file) const {
        if (excluded_.empty() || !file.starts_with(directory)) return false;
        file.remove_prefix(directory.size());
        return file.size()>34 && file[33]=='/' && excluded_.contains(file.substr(0,33)) && mesh(file.substr(34));
    }
};
} // namespace pack
