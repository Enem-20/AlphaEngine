#pragma once
#include "ShaderCompiler.hpp"
#include "AssetFingerprint.hpp"
#include "StudioFiles.hpp"
#include <filesystem>

namespace Editor::Shaders {
namespace fs = std::filesystem;
using Path = fs::path;

struct Document {
    static constexpr Text extension = ".shadergraph.json";
    using Files = ShaderCompiler::Files;
    std::string name, original;
    Files hashes;
    Graph graph;
    static bool validName(Text name) {
        return !name.empty() && name.size() <= 48 && std::ranges::all_of(name, [](char c) {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        });
    }
    static std::string file(const std::string& key) { return "shaders/" + key + std::string(extension); }
    static Result<std::string> encode(const Graph& graph, const Files& hashes) {
        if (auto valid = graph.validate(); !valid) return fail(valid.error());
        if (!Alpha::Engine::MaterialRules::relativePath(graph.texture))
            return fail("Use a relative texture path under assets");
        Object maps;
        for (unsigned i = 0; i < Graph::MapCount; ++i) {
            if (!Alpha::Engine::MaterialRules::relativePath(graph.maps[i])) return fail("Invalid material map path");
            if (!graph.maps[i].empty()) maps[std::string(Graph::samplers[i])] = graph.maps[i];
        }
        Array list;
        for (const auto& n : graph.nodes)
            list.emplace_back(Object{{"id", n.id},
                                     {"op", spec(n.op).name},
                                     {"x", n.x},
                                     {"y", n.y},
                                     {"inputs", Array{n.inputs[0], n.inputs[1]}},
                                     {"values", values(n.values)}});
        Object generated;
        for (const auto& [key, hash] : hashes) generated[key] = hash;
        return Codec{}.serialize(Object{{"version", 1},
                                        {"nodes", std::move(list)},
                                        {"texture", graph.texture},
                                        {"maps", std::move(maps)},
                                        {"hdr", graph.hdr},
                                        {"generated", std::move(generated)},
                                        {"origin", values(graph.origin)},
                                        {"scale", values(graph.scale)},
                                        {"eye", values(graph.eye)}});
    }
    static int integer(const Value* v) {
        auto p = v ? v->getIf<std::int64_t>() : nullptr;
        return p && *p >= -32768 && *p <= 32768 ? int(*p) : -99999;
    }
    static bool vector(const Value* raw, Vector& out) {
        auto* data = raw ? raw->getIf<Array>() : nullptr;
        if (!data || data->size() != 4) return false;
        for (int i = 0; i < 4; ++i) {
            if (auto p = (*data)[i].getIf<double>(); p && std::abs(*p) <= 10000)
                out[i] = float(*p);
            else if (auto n = integer(&(*data)[i]); n != -99999)
                out[i] = float(n);
            else
                return false;
        }
        return true;
    }
    static Result<Document> decode(std::string data) {
        auto json = Codec{}.parse(data);
        if (!json || integer(json->find("version")) != 1) return fail("Unknown Shader Graph format");
        auto* nodes = json->find("nodes");
        auto* list = nodes ? nodes->getIf<Array>() : nullptr;
        if (!list || list->size() > Graph::limit) return fail("Invalid graph size");
        Document doc;
        auto& g = doc.graph;
        if (auto texture = json->find("texture")) {
            auto name = texture->getIf<std::string>();
            if (!name || !Alpha::Engine::MaterialRules::relativePath(*name)) return fail("Invalid albedo asset path");
            g.texture = *name;
        }
        if (auto hdr = json->find("hdr")) {
            auto enabled = hdr->getIf<bool>();
            if (!enabled) return fail("Invalid HDR setting");
            g.hdr = *enabled;
        }
        if (auto maps = json->find("maps")) {
            if (!maps->getIf<Object>()) return fail("Expected a set of PBR maps");
            for (unsigned i = 0; i < Graph::MapCount; ++i)
                if (auto value = maps->find(Graph::samplers[i])) {
                    auto path = value->getIf<std::string>();
                    if (!path || !Alpha::Engine::MaterialRules::relativePath(*path)) return fail("Invalid material map path");
                    g.maps[i] = *path;
                }
        }
        if (!vector(json->find("origin"), g.origin) || !vector(json->find("scale"), g.scale) ||
            !vector(json->find("eye"), g.eye))
            return fail("Missing graph transforms");
        for (auto& item : *list) {
            auto* type = item.find("op");
            auto* ports = item.find("inputs");
            if (!type || !ports) return fail("Missing graph node properties");
            auto* inputs = ports->getIf<Array>();
            auto* key = type->getIf<std::string>();
            if (!key || !inputs || inputs->size() != 2) return fail("Invalid graph node");
            auto it = std::ranges::find(ops, *key, &Spec::name);
            if (it == std::end(ops)) return fail("Unknown node type");
            Node node{integer(item.find("id")), Op(it - ops), integer(item.find("x")), integer(item.find("y"))};
            node.inputs = {integer(&inputs->front()), integer(&inputs->back())};
            if (node.x == -99999 || node.y == -99999 || !vector(item.find("values"), node.values))
                return fail("Invalid node coordinates or parameters");
            g.nodes.push_back(node);
        }
        if (auto status = g.validate(); !status) return fail(status.error());
        if (auto hashes = json->find("generated"); hashes && hashes->getIf<Object>())
            for (const auto& [key, hash] : *hashes->getIf<Object>())
                if (auto value = hash.getIf<std::string>(); value && value->size() == 16) doc.hashes[key] = *value;
        doc.original = std::move(data);
        return doc;
    }
};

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
        return Alpha::Engine::readDocumentFile(file);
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
    Status save(Document& doc, const std::string& name, bool draft = false) const {
        if (!Document::validName(name)) return fail("Name needs 1-48 letters, digits, _ or -");
        if (!root_.is_absolute() || !ordinary(root_)) return fail("Invalid project path");
        if (auto s = folder(assets_); !s) return s;
        auto compiled = draft ? Result<Document::Files>{Document::Files{}} : ShaderCompiler::build(doc.graph, name);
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
}
