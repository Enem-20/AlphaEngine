#include "AssetAudit.hpp"
#include "AssetBudget.hpp"
#include "AssetFingerprint.hpp"
#include "AssetReferences.hpp"
#include "AssetRegistry.hpp"
#include <Alpha/Engine/Authoring/LevelFormat.hpp>
#include <Alpha/Engine/Authoring/SceneFiles.hpp>
#include <Alpha/Engine/Authoring/SceneProject.hpp>
#include <Alpha/Engine/GameAssets.hpp>
#include <cstring>
#include <set>

namespace Editor {
namespace {
using namespace Alpha::Engine;
using Key = AssetAudit::Key;
using Bytes = AssetAudit::Bytes;
using Path = std::filesystem::path;
using Tokens = AssetReferenceTokens;
using Lookup = std::map<std::string, Key, std::less<>>;

Path localPath(std::string_view name) { return Path(std::u8string(name.begin(), name.end())); }

bool explicitAsset(std::string_view name) {
    if (name.ends_with(".origin.json")) return true;
    if (!name.contains('.') || name.contains('$') || name.contains('*') || name.ends_with('/')) return false;
    constexpr std::string_view dirs[]{"assets/", "UI/", "Lua/", "materials/", "models/", "textures/",
        "scenes/", "origins/", "ui/", "audio/", "fonts/", "shaders/", "sprites/", "animations/", "splines/"};
    return std::ranges::any_of(dirs, [&](auto dir) { return name.starts_with(dir); });
}

// Compress the graph to one edge per pair, even for repeated materials and
// palettes. Token lookup needs the whole project index before scanning files.
class Dependencies {
    AssetAudit& out_;
    const Lookup& byPath_;
    const Lookup& byGuid_;
    Tokens tokens_;
public:
    Dependencies(AssetAudit& out, const Lookup& paths, const Lookup& ids)
        : out_(out), byPath_(paths), byGuid_(ids) {}
    void palette(const std::string& path, const std::string& text) { tokens_.indexPalettes(path, text); }
    void scan(Key owner, const std::string& text) {
        auto& file = out_.files[owner];
        std::set<std::string, std::less<>> missing;
        auto found = [&](Key key) {
            if (key != owner) file.uses.push_back(key);
            return true;
        };
        auto match = [&](std::string_view path) {
            auto pos = byPath_.find(path);
            return pos != byPath_.end() && out_.files[pos->second].asset && found(pos->second);
        };
        tokens_.scan(file.path, text, [&](std::string_view value) {
            if (auto id = byGuid_.find(value); id != byGuid_.end()) found(id->second);
            else if (!tokens_.candidates(value, match) && file.asset && explicitAsset(value))
                missing.emplace(value);
            return false; // Continue past the first matching token.
        }, [&](std::string_view sidecar) { match(sidecar); return false; });
        for (auto& name : missing) out_.issues.push_back({"Missing " + name, owner});
        std::ranges::sort(file.uses);
        file.uses.erase(std::ranges::unique(file.uses).begin(), file.uses.end());
        for (Key target : file.uses) out_.files[target].users.push_back(owner);
        out_.links += file.uses.size();
    }
};

// Fingerprints are just a filter. Never label unequal content as duplicate,
// even if two hashes collide.
bool sameFileContents(const Path& left, const Path& right, Bytes size, std::stop_token stop) {
    Alpha::IO::InputFile a(left, Alpha::IO::binary), b(right, Alpha::IO::binary);
    char x[16384], y[16384];
    while (!stop.stop_requested() && size) {
        auto count = std::min<Bytes>(sizeof x, size);
        if (!a.read(x, count) || !b.read(y, count) || std::memcmp(x, y, count)) return false;
        size -= count;
    }
    return !size && a.peek() == -1 && b.peek() == -1 && !a.bad() && !b.bad();
}

void duplicatesIn(const Path& root, AssetAudit& out, std::stop_token stop) {
    auto& sizes = out.sizes;
    for (std::size_t first = 0; first < sizes.size() && !stop.stop_requested();) {
        const auto bytes = out.files[sizes[first]].bytes;
        auto last = first + 1;
        while (last < sizes.size() && out.files[sizes[last]].bytes == bytes) ++last;
        if (last - first > 1 && bytes) {
            std::map<std::string, std::vector<Key>, std::less<>> digests;
            for (auto i = first; i < last && !stop.stop_requested(); ++i) {
                auto& entry = out.files[sizes[i]];
                auto file = root / localPath(entry.path);
                auto stamp = AssetFingerprint::read(file);
                if (!stamp || stamp->size != bytes) {
                    out.issues.push_back({"Cannot verify content. Rescan after changes", sizes[i]});
                    continue;
                }
                auto& matches = digests[stamp->digest];
                for (Key other : matches)
                    if (sameFileContents(root / localPath(out.files[other].path), file, bytes, stop)) {
                        entry.sameAs = other;
                        out.duplicates.push_back(sizes[i]);
                        out.redundant += bytes;
                        break;
                    }
                if (entry.sameAs == AssetAudit::none) matches.push_back(sizes[i]);
            }
        }
        first = last;
    }
}

void scenesIn(const Path& root, AssetAudit& out, const Lookup& paths, std::stop_token stop) {
    using namespace Alpha::Engine::Authoring;
    auto key = [&](std::string_view path) {
        auto it = paths.find(path);
        return it == paths.end() ? AssetAudit::none : it->second;
    };
    Bytes largest{}, second{};
    const auto index = key("assets/scenes.json");
    Key source = index;
    if (index != AssetAudit::none) {
        SceneFiles files;
        auto data = files.load<SceneProject<LevelFormat>>(root / "assets/scenes.json", nullptr);
        if (!data) out.issues.push_back({data.error(), index});
        else {
            out.scenes = data->scenes.size();
            for (const auto& scene : data->scenes) {
                const auto n = scene.objects.size();
                if (n > largest) {
                    second = largest;
                    largest = n;
                    source = key("assets/" + std::string(files.sourcePath(scene.name)));
                } else if (n > second) second = n;
            }
        }
    }
    AssetBudget budget(out);
    budget.scenes(root, key("limits.json"), largest, second, source);
    if (stop.stop_requested()) return;
    budget.linked(root, stop, [&](const Path& path, const std::string& label) {
        // Use the game reader for index validation, sector checksums and
        // payload lengths. Do not decompress or instantiate resources.
        GameAssets pack;
        if (auto status = pack.open(Tokens::utf8(path).c_str()); !status) {
            out.issues.push_back({label + "   " + status.error()});
            return;
        }
        const auto start = out.packed.size();
        Bytes added{};
        char buffer[4096];
        auto checked = pack.each("", buffer, [&](const char* name, unsigned size) -> Status {
            if (stop.stop_requested()) return fail("Audit cancelled");
            out.packed.push_back({label, name, size, key("assets/" + std::string(name))});
            added += size;
            return {};
        });
        if (checked) out.payloadBytes += added;
        else {
            out.packed.resize(start);
            out.issues.push_back({label + "   " + checked.error()});
        }
    });
    std::ranges::sort(out.packed, std::greater<>{}, &AssetAudit::Payload::bytes);
}
}

Alpha::Engine::Result<AssetAudit> AssetAudit::inspect(const Path& project, std::stop_token stop) {
    std::error_code error;
    const auto root = std::filesystem::canonical(project, error);
    if (error) return fail("Cannot open project for audit");
    AssetAudit out;
    ProjectFileIndex files;
    files.projectSourcesOnly();
    if (auto status = files.update(root, stop); !status) return fail(status.error());
    Lookup paths, guids;
    Dependencies graph(out, paths, guids);
    files.each([&](const ProjectFileIndex::Entry& entry) {
        if (stop.stop_requested()) return false;
        bool asset = AssetRegistry::managed(entry.path.lexically_relative(root));
        if (!asset && !Tokens::source(entry.path)) return true;
        auto size = std::filesystem::file_size(entry.path, error);
        if (error) {
            out.issues.push_back({"Cannot read size of " + entry.label});
            return true;
        }
        const auto id = out.files.size();
        paths.emplace(entry.label, id);
        out.files.push_back({entry.label, size, asset});
        if (asset) {
            out.sizes.push_back(id);
            out.total += size;
        }
        if (entry.label.starts_with("assets/ui/styles/") && entry.label.ends_with(".style.json"))
            if (auto text = readDocumentFile(entry.path)) graph.palette(entry.label, *text);
        return true;
    });
    if (stop.stop_requested()) return fail("Audit cancelled");
    AssetRegistry registry;
    if (auto status = registry.open(root); !status) out.issues.push_back({status.error()});
    else for (const auto& [file, guid] : registry.entries()) {
        auto name = Tokens::utf8(file.lexically_relative(root));
        if (auto pos = paths.find(name); pos != paths.end()) guids.emplace(guid, pos->second);
        else out.issues.push_back({"GUID points to missing " + name});
    }
    files.each([&](const ProjectFileIndex::Entry& entry) {
        if (stop.stop_requested()) return false;
        if (!Tokens::source(entry.path)) return true;
        if (auto pos = paths.find(entry.label); pos != paths.end()) {
            auto text = readDocumentFile(entry.path);
            if (text) graph.scan(pos->second, *text);
            else out.issues.push_back({"Cannot read references", pos->second});
        }
        return true;
    });
    if (stop.stop_requested()) return fail("Audit cancelled");
    std::ranges::sort(out.sizes, [&](Key a, Key b) {
        if (out.files[a].bytes == out.files[b].bytes) return out.files[a].path < out.files[b].path;
        return out.files[a].bytes > out.files[b].bytes;
    });
    for (Key key : out.sizes) {
        const auto& file = out.files[key];
        if (file.users.empty() && file.path != "assets/scenes.json" && file.path != "src/ui.lua")
            out.unlinked.push_back(key);
    }
    duplicatesIn(root, out, stop);
    if (!stop.stop_requested()) scenesIn(root, out, paths, stop);
    if (stop.stop_requested()) return fail("Audit cancelled");
    return out;
}

AssetAudit::Bytes AssetAudit::footprint(Key file) const {
    if (file >= files.size()) return 0;
    std::vector<bool> seen(files.size());
    std::vector<Key> pending{file};
    seen[file] = true;
    Bytes total{};
    while (!pending.empty()) {
        const auto& entry = files[pending.back()];
        pending.pop_back();
        if (entry.asset) total += entry.bytes;
        for (Key other : entry.uses)
            if (!seen[other]) {
                seen[other] = true;
                pending.push_back(other);
            }
    }
    return total;
}

Alpha::Engine::Status AssetAudit::save(const Path& file) const {
    using Alpha::Json::Array;
    using Alpha::Json::Object;
    auto names = [&](const std::vector<Key>& keys) {
        Array labels;
        for (Key key : keys) labels.emplace_back(files[key].path);
        return labels;
    };
    Array entries, findings, limits, payloads, captures;
    for (const auto& p : emulator)
        captures.emplace_back(Object{{"file",p.path},{"frames",p.frames},{"budgetNs",p.budget},
            {"p50Ns",p.p50},{"p95Ns",p.p95},{"p99Ns",p.p99},{"peakNs",p.peak},{"late",p.late},
            {"held",p.held},{"ram",p.ram},{"width",p.width},{"height",p.height},{"moving",p.moving}});
    for (const auto& item : packed)
        payloads.emplace_back(Object{{"archive", item.archive}, {"path", item.path}, {"bytes", item.bytes}});
    for (const auto& entry : files) {
        if (!entry.asset && entry.uses.empty()) continue;
        Object record{{"path", entry.path}, {"sourceBytes", entry.bytes}, {"asset", entry.asset},
                      {"references", names(entry.uses)}};
        if (entry.sameAs != none) record["sameAs"] = files[entry.sameAs].path;
        entries.emplace_back(std::move(record));
    }
    for (const auto& issue : issues)
        findings.emplace_back(Object{{"file", issue.file == none ? "" : files[issue.file].path}, {"detail", issue.detail}});
    for (const auto& budget : budgets) {
        Object row{{"name", budget.name}, {"used", budget.used}, {"limit", budget.limit}, {"unit", budget.unit()}};
        if (!budget.palette.empty()) {
            Array colors;
            for (auto word : budget.palette) colors.emplace_back(word);
            row["cramWords"] = std::move(colors);
        }
        limits.emplace_back(std::move(row));
    }
    auto json = Alpha::Json::Codec{}.serialize(Object{{"schema", 1}, {"sourceBytes", total}, {"duplicateBytes", redundant},
        {"validatedScenes", scenes}, {"files", std::move(entries)}, {"issues", std::move(findings)},
        {"packed", std::move(payloads)}, {"payloadBytes", payloadBytes}, {"emulator", std::move(captures)},
        {"withoutIncomingReferences", names(unlinked)}, {"budgets", std::move(limits)}});
    if (!json) return fail(json.error());
    return createDocumentFile(file, *json);
}
}
