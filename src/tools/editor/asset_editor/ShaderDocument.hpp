#pragma once
#include <Alpha/Engine/Authoring/ShaderGraphDocument.hpp>
#include "ShaderCompiler.hpp"
#include "AssetFingerprint.hpp"
#include "StudioFiles.hpp"
#include <filesystem>
#include <chrono>

namespace Editor::Shaders {
using Alpha::Engine::Authoring::Shaders::Document;
namespace fs = std::filesystem;
using Path = fs::path;


class Storage {
    Path root_, assets_;
    StudioFiles* files_;
    Status commit(const std::vector<ProjectChange>& changes) const {
        return files_ ? files_->commit(root_, changes) : ProjectChanges::commit(root_, changes);
    }
    bool ordinary(const Path& file) const {
        std::error_code ec;
#ifdef _WIN32
        auto flags = GetFileAttributesW(file.c_str());
        if (flags == INVALID_FILE_ATTRIBUTES || (flags & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
#endif
        return fs::canonical(file, ec) == file && !ec;
    }
    bool safe(const Path& file) const {
        std::error_code ec;
        return root_.is_absolute() && ordinary(root_) && ordinary(assets_) &&
               (file.parent_path() == assets_ || ordinary(file.parent_path())) &&
               fs::is_regular_file(fs::symlink_status(file, ec)) && !ec && ordinary(file) &&
               fs::hard_link_count(file, ec) == 1 && !ec && fs::file_size(file, ec) <= 1024 * 1024 && !ec;
    }
    Status folder(const Path& path) const {
        std::error_code ec;
        if (fs::symlink_status(path, ec).type() == fs::file_type::not_found && !fs::create_directory(path, ec))
            return fail("Cannot create graph output folder");
        if (!ordinary(path) || !fs::is_directory(path, ec)) return fail("Unsafe graph output folder");
        return {};
    }
    Result<std::string> read(const Path& file) const {
        if (!safe(file)) return fail("Invalid file or unsafe path");
        auto bytes = StudioFiles::resolve(files_).read(file);
        if (bytes && bytes->size() > 1024 * 1024) return fail("Oversized shader graph file");
        return bytes;
    }
    static bool missing(const Path& file) {
        std::error_code ec;
        return fs::symlink_status(file, ec).type() == fs::file_type::not_found;
    }

  public:
    explicit Storage(Path root, StudioFiles* files = nullptr)
        : root_(std::move(root)), assets_(root_ / "assets"), files_(files) {}
    std::vector<std::string> list() const {
        std::vector<std::string> result;
        auto dir = assets_ / "shaders";
        if (!ordinary(root_) || !ordinary(assets_) || !ordinary(dir)) return result;
        std::error_code ec;
        for (fs::directory_iterator it(dir, ec), end; it != end && !ec; it.increment(ec)) {
            auto name = it->path().filename().generic_string();
            if (!name.ends_with(Document::extension) || !safe(it->path())) continue;
            name.resize(name.size() - Document::extension.size());
            if (Document::validName(name)) result.push_back(name);
        }
        std::ranges::sort(result);
        return result;
    }
    Result<Document> open(Path path) const {
        if (path.is_relative()) path = root_ / path;
        auto name = path.filename().generic_string();
        if (!name.ends_with(Document::extension)) return fail("Expected a .shadergraph.json file");
        name.resize(name.size() - Document::extension.size());
        if (!Document::validName(name) || path != assets_ / Document::file(name))
            return fail("Open a graph from assets/shaders");
        if (files_)
            if (auto s = files_->check(path); !s) return fail(s.error());
        auto bytes = read(path);
        if (!bytes) return fail(bytes.error());
        auto doc = Document::decode(std::move(*bytes));
        if (doc) doc->name = name;
        return doc;
    }
    Path source(const std::string& name) const { return assets_/Document::file(name); }
    Result<Graph> graph(const std::string& name) const {
        auto doc=open(source(name));
        if (!doc) return fail(doc.error());
        return std::move(doc->graph);
    }
    Result<Document> fromMaterial(const Path& path) const {
        auto relative=path.lexically_relative(assets_);
        if (relative.empty() || relative.has_root_path() || *relative.begin()==".." || path.extension()!=".mat")
            return fail("Choose a project material");
        auto bytes=read(path);
        if (!bytes) return fail(bytes.error());
        auto parsed=Alpha::Engine::MaterialDocument::decode(std::as_bytes(std::span(*bytes)));
        if (!parsed) return fail(parsed.error());
        auto& material=**parsed;
        const Path shader(material.shader);
        auto key=shader.stem().generic_string();
        if (shader.parent_path()=="shaders" && Document::validName(key) && !missing(source(key)))
            return open(source(key));
        // Seed a new graph without taking ownership of the artist's original material or shader.
        Document doc;
        auto base=path.stem().generic_string();
        if (!Document::validName(base)) base="Surface";
        base=base.substr(0,34)+"Graph";
        for (unsigned i=1;i<=1024;++i) {
            auto name=base+(i==1 ? std::string{} : std::to_string(i));
            if (missing(source(name)) && missing(assets_/"materials"/(name+".mat")) &&
                missing(assets_/"shaders"/(name+".slang")) && missing(assets_/"graphics"/(name+".json"))) {
                doc.name=std::move(name);
                break;
            }
        }
        if (doc.name.empty()) return fail("Choose a unique graph name");
        auto& graph=doc.graph;
        graph=Graph::preset(false);
        graph.get(graph.first(Op::Color)->id)->values={material.r,material.g,material.b,material.a};
        if (!material.texture.empty()) {
            graph.texture=material.texture;
            graph.get(graph.first(Op::Tint)->id)->op=Op::Texture;
        }
        return doc;
    }
    Status save(Document& doc, const std::string& name, bool draft = false) const {
        if (!Document::validName(name)) return fail("Name needs 1-48 letters, digits, _ or -");
        if (!root_.is_absolute() || !ordinary(root_)) return fail("Invalid project path");
        if (auto s = folder(assets_); !s) return s;
        auto compiled = draft ? Result<Document::Files>{Document::Files{}} :
            ShaderCompiler::build(doc.graph,name,[this](const auto& key){return graph(key);});
        if (!compiled) return fail(compiled.error());
        const bool same = name == doc.name && !doc.original.empty();
        auto hashes = same ? doc.hashes : Document::Files{};
        for (const auto& [key, data] : *compiled) hashes[key] = AssetFingerprint::hash(data);
        auto encoded = Document::encode(doc.graph, hashes);
        if (!encoded) return fail(encoded.error());
        const auto graphKey = Document::file(name);
        (*compiled)[graphKey] = *encoded;
        std::vector<ProjectChange> changes;
        for (auto& [key, data] : *compiled) {
            ProjectChange change;
            change.path = assets_ / key;
            if (auto s = folder(change.path.parent_path()); !s) return s;
            if (missing(change.path)) {
                if (same && key == graphKey && !doc.original.empty())
                    return fail("Graph deleted on disk. Save under another name.");
                change.kind = ProjectChange::Kind::Create;
            } else {
                auto previous = read(change.path);
                if (!previous) return fail(previous.error());
                if (!same || (key == graphKey ? *previous != doc.original
                                              : !doc.hashes.contains(key) ||
                                                    AssetFingerprint::hash(*previous) != doc.hashes.at(key)))
                    return fail("File exists or changed outside the graph: " + key);
                if (*previous == data) continue;
                change.before = std::move(*previous);
            }
            change.after = std::move(data);
            changes.push_back(std::move(change));
        }
        if (auto s = commit(changes); !s) return s;
        doc.original = std::move(*encoded);
        doc.hashes = std::move(hashes);
        doc.name = name;
        return {};
    }
    Status activate(const Document& doc) const {
        if (!Document::validName(doc.name)) return fail("Save the graph first");
        auto key = "graphics/" + doc.name + ".json";
        auto data = read(assets_ / key);
        if (!data || !doc.hashes.contains(key) || AssetFingerprint::hash(*data) != doc.hashes.at(key))
            return fail("Regenerate the graph profile first");
        std::vector<ProjectChange> changes;
        ProjectChange config;
        config.path = assets_ / "graphics.json";
        if (!missing(config.path)) {
            auto previous = read(config.path);
            if (!previous) return fail(previous.error());
            if (*previous == *data) return {};
            if (auto s = folder(assets_ / "graphics"); !s) return s;
            ProjectChange backup;
            backup.path = assets_ / "graphics" / ("before-" + AssetFingerprint::hash(*previous) + ".json");
            if (missing(backup.path)) {
                backup.kind = ProjectChange::Kind::Create;
                backup.after = *previous;
                changes.push_back(std::move(backup));
            } else if (read(backup.path) != previous)
                return fail("Cannot preserve existing graphics profile");
            config.before = std::move(*previous);
        } else
            config.kind = ProjectChange::Kind::Create;
        config.after = std::move(*data);
        changes.push_back(std::move(config));
        return commit(changes);
    }
};

// Keep disk reads out of node dragging and slider edits. Saving always re-reads linked documents.
class Library {
    using Clock=std::chrono::steady_clock;
    struct Entry {
        fs::file_time_type time;
        Result<Graph> value;
        bool used{};
    };
    std::map<std::string,Entry> graphs_;
    Clock::time_point next_{};
    static fs::file_time_type stamp(const Path& path) {
        std::error_code ec;
        auto time=fs::last_write_time(path,ec);
        return ec ? fs::file_time_type::min() : time;
    }
public:
    bool changed(const Storage& storage) {
        if (graphs_.empty() || Clock::now()<next_) return false;
        next_=Clock::now()+std::chrono::milliseconds(400);
        return std::erase_if(graphs_,[&](auto& pair){
            return pair.second.time!=stamp(storage.source(pair.first));
        })!=0;
    }
    Result<Graph> resolve(const Storage& storage,const Graph& graph,Text name) {
        for (auto& [_,entry] : graphs_) entry.used=false;
        auto resolved=Subgraphs::resolve(graph,name,[&](const std::string& key)->Result<std::reference_wrapper<const Graph>>{
            auto it=graphs_.find(key);
            if (it==graphs_.end()) {
                auto time=stamp(storage.source(key));
                it=graphs_.emplace(key,Entry{time,storage.graph(key)}).first;
            }
            it->second.used=true;
            if (!it->second.value) return fail(it->second.value.error());
            return std::cref(*it->second.value);
        });
        std::erase_if(graphs_,[](auto& item){return !item.second.used;});
        return resolved;
    }
};
}
