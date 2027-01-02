#pragma once
#include <Alpha/Engine/Authoring/AssetInput.hpp>
#include <Alpha/Json/Json.hpp>
#include <array>
#include <cstdlib>
#include <Alpha/Contracts/IO.hpp>
#include <map>
#include <optional>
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
    Alpha::IO::OutputFile output(temp,Alpha::IO::binary|Alpha::IO::trunc);
    output.write(data.data(),std::size_t(data.size()));
    output.close();
    if (!output) return fail("Cannot write "+utf8(temp));
    fs::rename(temp,file,ec);
    if (ec) return fail("Cannot publish "+utf8(file));
    return {};
}

struct Settings {
    std::string textureCompression{"rgba8"};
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
                else if (name=="textureCompression") {
                    const auto* mode = value.getIf<std::string>();
                    if (!mode || (*mode!="rgba8" && *mode!="bc" && *mode!="etc2"))
                        return fail("Expected textureCompression rgba8, bc or etc2");
                    textureCompression = *mode;
                }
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

inline constexpr std::size_t indexLimit=32u<<20;
inline std::optional<Json::Object> loadIndex(const Path& folder) {
    std::error_code ec;
    if (!fs::is_directory(folder,ec) || fs::is_symlink(folder,ec) || ec || !local(folder,"index.json")) return {};
    if (auto bytes=Authoring::assetBytes(folder/"index.json",indexLimit))
        if (auto data=Json::Codec{}.parse(*bytes); data && data->getIf<Json::Object>())
            return std::move(*data->getIf<Json::Object>());
    return {};
}
inline Json::Object readIndex(const Path& folder) {
    return loadIndex(folder).value_or(Json::Object{});
}

inline bool generated(Text name) {
    return name.starts_with("assets/") || name.starts_with("animations/") ||
           name=="SplinePaths.hpp" || name=="spline-objects.json";
}

// Metadata is published last. Keep originals on the same filesystem so even
// a failed rename late in the batch can restore the previous generation.
class Publication {
    struct Change {
        Path file;
        std::string stamp;
        bool removal{},saved{},installed{};
    };
    Path output_,backup_;
    std::vector<Change> changes_;
    static bool matches(const Path& file,Text expected) {
        std::error_code ec;
        // A project with no inputs has a valid zero-byte dependencies.txt.
        if (expected==hash("") && fs::is_regular_file(file,ec) && fs::file_size(file,ec)==0 && !ec) return true;
        return digest(file)==expected;
    }
    Status apply(Change& c) {
        const auto dest=output_/c.file;
        std::error_code ec;
        if (!local(output_,c.file)) return fail("Unsafe output "+utf8(dest));
        if (fs::exists(dest,ec)) {
            auto original=backup_/c.file;
            if (!fs::is_regular_file(dest,ec)) return fail("Expected regular output "+utf8(dest));
            fs::create_directories(original.parent_path(),ec);
            if (!ec) fs::rename(dest,original,ec);
            c.saved=!ec;
        }
        if (ec) return fail("Cannot back up "+utf8(dest));
        if (c.removal) {
            // Reject edits made between the preflight and the rename.
            if (c.saved && !matches(backup_/c.file,c.stamp))
                return fail("Cannot remove changed generated file "+utf8(c.file));
        } else {
            fs::create_directories(dest.parent_path(),ec);
            if (!ec) fs::rename(output_/".pending"/c.file,dest,ec);
            if (ec) return fail("Cannot publish "+utf8(dest));
            c.installed=true;
        }
        return {};
    }
    bool cleanup(bool rollback) {
        std::error_code ec;
        bool ok=true;
        for (auto it=changes_.rbegin();it!=changes_.rend();++it) {
            const auto dest=output_/it->file,original=backup_/it->file;
            // Never overwrite an intervening edit to recover a previous version.
            if (rollback && it->installed &&
                (!local(output_,it->file) || !matches(dest,it->stamp) || !fs::remove(dest,ec))) {
                ok=false;
                continue;
            }
            if (!it->saved) continue;
            if (rollback) {
                if (fs::exists(dest,ec) || ec || !local(output_,it->file)) {
                    ok=false;
                    continue;
                }
                fs::rename(original,dest,ec);
            } else fs::remove(original,ec);
            if (ec) ok=false;
            // Remove only empty directories created for our own backups.
            for (auto dir=original.parent_path();dir!=backup_ && fs::remove(dir,ec);dir=dir.parent_path()) {}
        }
        return fs::remove(backup_,ec) && ok;
    }
public:
    explicit Publication(const Path& output) : output_(output),backup_(output/".rollback") {}
    void replace(const std::string& name,std::string stamp) {
        changes_.push_back({path(name),std::move(stamp)});
    }
    void remove(const Path& file,const std::string& stamp) {
        changes_.push_back({file,stamp,true});
    }
    Status metadata(const std::string& name,Text bytes) {
        auto stamp=hash(bytes);
        if (!local(output_,path(name))) return fail("Unsafe output "+name);
        if (matches(output_/path(name),stamp)) return {};
        const auto tmp=Path(".pending")/path(name);
        if (!local(output_,tmp)) return fail("Unsafe staging path");
        if (auto s=write(output_/tmp,bytes); !s) return s;
        replace(name,std::move(stamp));
        return {};
    }
    Status commit() {
        if (changes_.empty()) return {};
        std::error_code ec;
        if (!fs::create_directory(backup_,ec)) return fail("Cannot create backup directory "+utf8(backup_));
        for (auto& change : changes_)
            if (auto s=apply(change); !s) {
                if (!cleanup(true)) return fail(s.error()+". Check recovery files in "+utf8(backup_));
                return s;
            }
        if (!cleanup(false)) return fail("Published import but cannot clear backups in "+utf8(backup_));
        return {};
    }
};

// Each source owns its dependency list. A hit requires the exact same inputs and intact outputs.
class Cache {
    const Path source_,output_;
    std::string profile_;
    Json::Object prior_,next_,shared_;
    Path seed_;
    bool triedSeed_{};
    std::map<std::string,std::string> published_,hashes_;
    std::set<std::string> claimed_, staged_;
    unsigned built_{},cached_{},restored_{};
    Status indexStatus_;
    Status invalidIndex() const {
        return fail("Missing or invalid index.json. Restore the index or move the import directory aside and rebuild: "+utf8(output_));
    }
    Status readLocal() {
        std::error_code ec;
        if (fs::exists(output_/".rollback",ec) || ec)
            return fail("Unfinished import. Check recovery files in "+utf8(output_/".rollback"));
        if (auto index=loadIndex(output_)) {
            prior_=std::move(*index);
            return {};
        }
        // An optional seed can be ignored. Losing local ownership records
        // would leave removed actors and spline placements in the build.
        for (auto name : {"index.json","dependencies.txt","animations","assets","SplinePaths.hpp","spline-objects.json"})
            if (!local(output_,name) || fs::exists(output_/name,ec) || ec) return invalidIndex();
        return {};
    }
    const std::string& input(const std::string& key) {
        auto [it,added]=hashes_.try_emplace(key);
        if (added && local(source_,path(key))) it->second=digest(source_/path(key));
        return it->second;
    }
    static const Json::Object* table(const Json::Value& item,Text key) {
        auto* data=item.find(key);
        return data ? data->getIf<Json::Object>() : nullptr;
    }
    // A trusted read-only snapshot is optional. Load it lazily on the first
    // local miss. A warm build must never depend on a network share.
    bool restore(const std::string& key,Text group) {
        if (!triedSeed_) {
            triedSeed_=true;
            if (auto* dir=std::getenv("ALPHA_IMPORT_SEED"); dir && *dir) {
                seed_=Path(dir).lexically_normal();
                if (seed_.is_absolute() && seed_!=output_) shared_=readIndex(seed_);
            }
        }
        return !shared_.empty() && reuse(key,group,shared_,true);
    }
    bool reuse(const std::string& key,Text group,const Json::Object& index,bool copy=false) {
        auto found=index.find(key);
        if (found==index.end()) return false;
        auto* membership=found->second.find("group");
        if (!group.empty() && (!membership || !membership->getIf<std::string>() ||
            *membership->getIf<std::string>()!=group)) return false;
        auto* files=table(found->second,"files");
        auto* inputs=table(found->second,"inputs");
        auto* version=found->second.find("profile");
        if (!version || !version->getIf<std::string>() || *version->getIf<std::string>()!=profile_ ||
            !files || !inputs || !inputs->contains(key)) return false;
        for (auto& [name,value] : *inputs)
            if (!value.getIf<std::string>() || input(name).empty() || input(name)!=*value.getIf<std::string>())
                return false;
        // Stage files independently. Commit no bookkeeping until the entire
        // record passes validation. A partial seed falls back to conversion.
        std::vector<std::string> pending;
        for (auto& [name,value] : *files) {
            auto* stamp=value.getIf<std::string>();
            auto relative=path(name);
            if (!stamp || stamp->empty() || *stamp=="missing" || !generated(name) ||
                name.find_first_of("\r\n;\\:")!=name.npos || !local(output_,relative)) return false;
            if (auto it=published_.find(name); it!=published_.end()) {
                if (it->second!=*stamp) return false;
                continue;
            }
            if (digest(output_/relative)==*stamp) continue;
            const auto tmp=Path(".pending")/relative;
            if (!copy || !local(seed_,relative) || !local(output_,tmp)) return false;
            auto bytes=Authoring::assetBytes(seed_/relative,256u<<20);
            if (!bytes || hash(*bytes)!=*stamp || !write(output_/tmp,*bytes)) return false;
            pending.push_back(name);
        }
        staged_.insert(pending.begin(),pending.end());
        for (auto& [name,value] : *files) published_[name]=*value.getIf<std::string>();
        if (auto* link=found->second.find("linked"); link && link->getIf<std::string>())
            claimed_.insert(*link->getIf<std::string>());
        next_[key]=found->second;
        ++cached_;
        if (copy) ++restored_;
        return true;
    }
public:
    Cache(Path source,Path output,std::string profile) : source_(std::move(source)),output_(std::move(output)),
        profile_(std::move(profile)),indexStatus_(readLocal()) {}
    Status cook(const std::string& key,auto&& convert,Text group={}) {
        if (!indexStatus_) return indexStatus_;
        if (claimed_.contains(key) || reuse(key,group,prior_) || restore(key,group)) return {};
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
                                {"profile",profile_},{"linked",batch.linked},{"group",std::string(group)}};
        ++built_;
        return {};
    }
    Status finish() {
        if (!indexStatus_) return indexStatus_;
        std::string dependencies;
        for (auto& [key,stamp] : hashes_) {
            if (key.find_first_of("\r\n;\\")!=key.npos) return fail("Unsupported dependency name");
            if (!stamp.empty() && stamp!="missing") dependencies+=key+'\n';
        }
        Publication publication(output_);
        std::set<std::string> removals;
        for (auto& [source,record] : prior_) {
            auto* files=table(record,"files");
            auto* inputs=table(record,"inputs");
            if (!files || !inputs || !inputs->contains(source)) return invalidIndex();
            for (auto& [name,value] : *files) {
                if (published_.contains(name)) continue;
                const auto key=path(name);
                auto* stamp=value.getIf<std::string>();
                if (!stamp || stamp->empty() || *stamp=="missing" || !generated(name) || !local(output_,key))
                    return invalidIndex();
                std::error_code ec;
                if (!fs::exists(output_/key,ec) && !ec) continue;
                if (ec || digest(output_/key)!=*stamp) return fail("Cannot remove changed generated file "+name);
                if (removals.insert(name).second) publication.remove(key,*stamp);
            }
        }
        auto data=Json::Codec{}.serialize(next_);
        if (!data) return fail(data.error());
        if (data->size()>indexLimit) return fail("Import index.json exceeds 32 MiB");
        for (auto& name : staged_) publication.replace(name,published_.at(name));
        if (auto s=publication.metadata("dependencies.txt",dependencies); !s) return s;
        if (auto s=publication.metadata("index.json",*data); !s) return s;
        if (auto s=publication.commit(); !s) return s;
        Alpha::IO::out()<<"Assets imported "<<built_<<", cached "<<cached_<<", restored "<<restored_<<'\n';
        return {};
    }
};
}
