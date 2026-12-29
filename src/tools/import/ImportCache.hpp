#pragma once
#include <Alpha/Engine/Authoring/AssetInput.hpp>
#include <Alpha/Json/Json.hpp>
#include <array>
#include <iostream>
#include <map>
#include <set>

namespace imports {
namespace fs = std::filesystem;
namespace Json = Alpha::Json;
using namespace Alpha::Engine;
using Path = fs::path;
using Text = std::string_view;
inline std::string utf8(const Path& file) {
    auto s=file.generic_u8string();
    return {s.begin(),s.end()};
}
inline Path path(Text text) { return Path(std::u8string(text.begin(),text.end())); }
inline bool local(const Path& base,const Path& key) {
    if (key.empty() || key.has_root_path()) return false;
    std::error_code ec;
    Path p=base;
    for (const auto& item : key) {
        if (item==".." || item=="." || item.empty()) return false;
        p/=item;
        if (fs::is_symlink(p,ec)) return false;
    }
    return true;
}
inline std::string hash(Text bytes) {
    std::uint64_t value = 14695981039346656037ull;
    for (unsigned char c : bytes) value=(value^c)*1099511628211ull;
    return std::to_string(value);
}
inline std::string digest(const Path& file) {
    std::error_code ec;
    if (!fs::exists(file,ec) && !ec) return "missing";
    auto data=Authoring::assetBytes(file,256u<<20);
    return data ? hash(*data) : "";
}
inline Status write(const Path& file,Text data) {
    std::error_code ec;
    fs::create_directories(file.parent_path(),ec);
    if (ec || fs::is_symlink(file,ec)) return fail("Unsafe output path");
    if (digest(file)==hash(data)) return {};
    auto temp=file;
    temp+=".importing";
    if (fs::is_symlink(temp,ec)) return fail("Unsafe temporary file");
    std::ofstream output(temp,std::ios::binary|std::ios::trunc);
    output.write(data.data(),std::streamsize(data.size()));
    output.close();
    if (!output) return fail("Cannot write "+utf8(temp));
    fs::rename(temp,file,ec);
    if (ec) return fail("Cannot publish "+utf8(file));
    return {};
}

struct Settings {
    double scale{1};
    bool flipV{}, textures{true}, materials{true}, includeModels{true}, generateLods{true};
    unsigned fps{}, maxVertices{262144}, maxBones{256}, influences{4};
    Status read(const Path& root,Text platform) {
        auto file=root/"import.settings.json";
        std::error_code ec;
        if (!fs::exists(file,ec) && !ec) return {};
        auto bytes=Authoring::assetBytes(file,1u<<20);
        if (!bytes) return fail(bytes.error());
        auto config=Json::Codec{}.parse(*bytes);
        if (!config || !config->getIf<Json::Object>()) return fail("Invalid import.settings.json");
        for (Text layer : {Text("default"),platform}) {
            auto entry=config->find(layer);
            if (!entry) continue;
            auto values=entry->getIf<Json::Object>();
            if (!values) return fail("Expected a platform import settings object");
            for (const auto& [name,value] : *values) {
                auto integer=value.getIf<std::int64_t>();
                auto real=value.getIf<double>();
                auto flag=value.getIf<bool>();
                if (name=="flipV" && flag) flipV=*flag;
                else if (name=="textures" && flag) textures=*flag;
                else if (name=="materials" && flag) materials=*flag;
                else if (name=="includeModels" && flag) includeModels=*flag;
                else if (name=="generateLods" && flag) generateLods=*flag;
                else if (name=="modelScale" && (integer || real)) {
                    scale=real ? *real : double(*integer);
                    if (!(scale>0 && scale<=100000)) return fail("modelScale must be positive and at most 100000");
                } else if (name=="animationFps" && integer && *integer>=0 && *integer<=240) fps=unsigned(*integer);
                else if (name=="maxVertices" && integer && *integer>=3 && *integer<=4194304) maxVertices=unsigned(*integer);
                else if (name=="maxBones" && integer && *integer>=1 && *integer<=256) maxBones=unsigned(*integer);
                else if (name=="influences" && integer && *integer>=1 && *integer<=4) influences=unsigned(*integer);
                else return fail("Invalid import setting "+std::string(layer)+"."+name);
            }
        }
        return {};
    }
};

struct Batch {
    std::vector<Path> dependencies;
    std::map<std::string,std::string> files;
    std::string linked;
};

// Each source owns its dependency list. A hit requires the exact same inputs and intact outputs.
class Cache {
    const Path source_,output_;
    std::string profile_;
    Json::Object prior_,next_;
    std::map<std::string,std::string> published_,hashes_;
    std::set<std::string> claimed_, staged_;
    unsigned built_{},cached_{};
    const std::string& input(const std::string& key) {
        auto [it,added]=hashes_.try_emplace(key);
        if (added && local(source_,path(key))) it->second=digest(source_/path(key));
        return it->second;
    }
    static const Json::Object* table(const Json::Value& item,Text key) {
        auto* data=item.find(key);
        return data ? data->getIf<Json::Object>() : nullptr;
    }
    bool reuse(const std::string& key) {
        auto found=prior_.find(key);
        if (found==prior_.end()) return false;
        auto* files=table(found->second,"files");
        auto* inputs=table(found->second,"inputs");
        auto* version=found->second.find("profile");
        if (!version || !version->getIf<std::string>() || *version->getIf<std::string>()!=profile_ ||
            !files || !inputs || !inputs->contains(key)) return false;
        for (auto& [name,value] : *inputs)
            if (!value.getIf<std::string>() || input(name).empty() || input(name)!=*value.getIf<std::string>())
                return false;
        for (auto& [name,value] : *files) {
            if (!value.getIf<std::string>() || !local(output_,path(name)) ||
                (published_.contains(name) && published_.at(name)!=*value.getIf<std::string>()) ||
                digest(output_/path(name))!=*value.getIf<std::string>()) return false;
        }
        for (auto& [name,value] : *files) published_[name]=*value.getIf<std::string>();
        if (auto* link=found->second.find("linked"); link && link->getIf<std::string>())
            claimed_.insert(*link->getIf<std::string>());
        next_[key]=found->second;
        ++cached_;
        return true;
    }
public:
    Cache(Path source,Path output,std::string profile) : source_(std::move(source)),output_(std::move(output)),
        profile_(std::move(profile)) {
        if (auto bytes=Authoring::assetBytes(output_/"index.json",32u<<20))
            if (auto data=Json::Codec{}.parse(*bytes); data && data->getIf<Json::Object>())
                prior_=std::move(*data->getIf<Json::Object>());
    }
    Status cook(const std::string& key,auto&& convert) {
        if (claimed_.contains(key) || reuse(key)) return {};
        Batch batch;
        batch.dependencies.push_back(source_/path(key));
        if (auto s=convert(batch); !s) return s;
        Json::Object inputs,files;
        for (auto& file : batch.dependencies) {
            auto relative=utf8(file.lexically_relative(source_));
            auto& stamp=input(relative);
            if (stamp.empty()) return fail("Invalid asset dependency: "+relative);
            inputs[relative]=stamp;
        }
        for (auto& [name,bytes] : batch.files) {
            if (!local(output_,path(name))) return fail("Unsafe generated path "+name);
            auto stamp=hash(bytes);
            auto [it,inserted]=published_.try_emplace(name,stamp);
            if (!inserted && it->second!=stamp) return fail("Two imports generate "+name);
            if (inserted && digest(output_/path(name))!=stamp) {
                auto tmp=Path(".pending")/path(name);
                if (!local(output_,tmp)) return fail("Unsafe staging path");
                if (auto s=write(output_/tmp,bytes); !s) return s;
                staged_.insert(name);
            }
            files[name]=stamp;
        }
        if (!batch.linked.empty()) claimed_.insert(batch.linked);
        next_[key]=Json::Object{{"inputs",std::move(inputs)},{"files",std::move(files)},
                                {"profile",profile_},{"linked",batch.linked}};
        ++built_;
        return {};
    }
    Status finish() {
        std::string dependencies;
        for (auto& [key,stamp] : hashes_) {
            if (key.find_first_of("\r\n;\\")!=key.npos) return fail("Unsupported dependency name");
            if (!stamp.empty() && stamp!="missing") dependencies+=key+'\n';
        }
        // Publish only after every converter and all conflicting target names were checked.
        for (auto& name : staged_) {
            std::error_code ec;
            auto file=output_/path(name);
            fs::create_directories(file.parent_path(),ec);
            if (!ec) fs::rename(output_/".pending"/path(name),file,ec);
            if (ec) return fail("Cannot publish "+name);
        }
        for (auto& [_,record] : prior_)
            if (auto* files=table(record,"files"))
                for (auto& [name,value] : *files) {
                    auto key=path(name);
                    if (published_.contains(name) || !local(output_,key) ||
                        (!name.starts_with("assets/") && !name.starts_with("animations/"))) continue;
                    std::error_code ec;
                    if (!fs::exists(output_/key,ec) && !ec) continue;
                    if (!value.getIf<std::string>() || digest(output_/key)!=*value.getIf<std::string>() ||
                        !fs::remove(output_/key,ec)) return fail("Cannot remove changed generated file "+name);
                }
        auto data=Json::Codec{}.serialize(next_);
        if (!data) return fail(data.error());
        if (auto s=write(output_/"dependencies.txt",dependencies); !s) return s;
        if (auto s=write(output_/"index.json",*data); !s) return s;
        std::cout<<"Assets imported "<<built_<<", cached "<<cached_<<'\n';
        return {};
    }
};
}
