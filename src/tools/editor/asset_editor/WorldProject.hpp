#pragma once
#include "EditorProject.hpp"

#include "AssetFingerprint.hpp"
#include "StudioDocument.hpp"
#include <Alpha/Engine/Authoring/WorldScene.hpp>
#include <Alpha/Engine/Authoring/WorldFiles.hpp>
#include <Alpha/Json/Json.hpp>
#include <charconv>

namespace Editor::World {
using namespace Alpha::Engine::Authoring;
using Hashes = std::vector<std::string>;
struct Draft {
    std::string scene;
    bool flat{};
    WorldSettings settings;
    std::vector<WorldRoute> routes{1};
    bool operator==(const Draft&) const = default;

    Result<std::string> encode(const Hashes& hashes, Alpha::Json::Object forecast = {}) const {
        using namespace Alpha::Json;
        Array rules, paths, outputs;
        for (auto [id, rule] : settings.rules)
            rules.emplace_back(
                Alpha::Json::Object{{"id", int(id)}, {"role", int(rule.role)}, {"residency", int(rule.residency)}});
        for (const auto& route : routes) {
            Array stops;
            for (auto p : route.points) {
                Alpha::Json::Object stop{{"x", p.x}, {"z", p.z}};
                if (p.y != WorldPoint::automatic) stop.emplace("y", p.y);
                stops.emplace_back(std::move(stop));
            }
            paths.emplace_back(Alpha::Json::Object{{"closed", route.closed}, {"points", std::move(stops)}});
        }
        for (const auto& hash : hashes) outputs.emplace_back(hash);
        Alpha::Json::Object document{{"version", 1},
                                      {"scene", scene},
                                      {"flat", flat},
                                      {"cell", settings.pitch},
                                      {"radius", settings.radius},
                                      {"height", settings.height},
                                      {"step", settings.step},
                                      {"slope", settings.slope},
                                      {"margin", settings.margin},
                                      {"side", int(settings.side)},
                                      {"budget", int(settings.budget)},
                                      {"assetRam", int(settings.ram)},
                                      {"assetVram", int(settings.vram)},
                                      {"psAssetRam", int(settings.psRam)},
                                      {"psAssetVram", int(settings.psVram)},
                                      {"assetOperations", int(settings.assetOperations)},
                                      {"assetMicros", int(settings.assetMicros)},
                                      {"stateBytes", int(settings.state)},
                                      {"psStateBytes", int(settings.psState)},
                                      {"rules", std::move(rules)},
                                      {"routes", std::move(paths)},
                                      {"outputs", std::move(outputs)}};
        if (!settings.exclusions.empty()) {
            Array areas;
            for (const auto& cut : settings.exclusions) {
                if (!cut.valid()) return fail("Invalid navigation exclusion");
                Alpha::Json::Object area{{"x0",cut.x0},{"z0",cut.z0},{"x1",cut.x1},{"z1",cut.z1}};
                if (cut.elevation != WorldPoint::automatic) {
                    area["y"] = cut.elevation;
                    area["tolerance"] = cut.tolerance;
                }
                areas.emplace_back(std::move(area));
            }
            document["version"] = 2;
            document.emplace("exclusions",std::move(areas));
        }
        if (!forecast.empty()) document.emplace("forecast", std::move(forecast));
        return Codec{}.serialize(document);
    }
    static Result<Draft> parse(std::string_view source, Hashes& hashes) {
        using namespace Alpha::Json;
        auto doc = Codec{}.parse(source);
        if (!doc) return fail(doc.error());
        auto number = [](const Value* v) {
            if (v) {
                if (auto* n = v->getIf<double>()) return float(*n);
                if (auto* n = v->getIf<std::int64_t>()) return float(*n);
            }
            return -1.e30f;
        };
        auto integer = [](const Value* v, unsigned cap = 0x7fffffffu) {
            auto* n = v ? v->getIf<std::int64_t>() : nullptr;
            return n && *n >= 0 && *n <= cap ? int(*n) : -1;
        };
        auto array = [](const Value* v) { return v ? v->getIf<Array>() : nullptr; };
        auto scene = doc->find("scene"), flat = doc->find("flat");
        const int version = integer(doc->find("version"));
        if ((version != 1 && version != 2) || !scene || !scene->getIf<std::string>() || !flat ||
            !flat->getIf<bool>())
            return fail("Invalid world document");
        Draft d;
        d.scene = *scene->getIf<std::string>();
        d.flat = *flat->getIf<bool>();
        auto& s = d.settings;
        if (version == 2 || doc->find("exclusions")) {
            auto areas = array(doc->find("exclusions"));
            if (!areas || areas->size() > WorldExclusion::limit) return fail("Invalid exclusion list");
            for (const auto& area : *areas) {
                WorldExclusion cut{number(area.find("x0")),number(area.find("z0")),
                                   number(area.find("x1")),number(area.find("z1"))};
                if (auto* y = area.find("y")) {
                    cut.elevation = number(y);
                    cut.tolerance = number(area.find("tolerance"));
                }
                if (!cut.valid()) return fail("Invalid navigation exclusion");
                s.exclusions.push_back(cut);
            }
        }
        s.pitch = number(doc->find("cell"));
        s.radius = number(doc->find("radius"));
        s.height = number(doc->find("height"));
        s.step = number(doc->find("step"));
        s.slope = number(doc->find("slope"));
        s.margin = number(doc->find("margin"));
        s.side = unsigned(integer(doc->find("side")));
        s.budget = unsigned(integer(doc->find("budget")));
        if (auto value = doc->find("assetRam")) s.ram = unsigned(integer(value));
        if (auto value = doc->find("assetVram")) s.vram = unsigned(integer(value));
        if (auto value = doc->find("psAssetRam")) s.psRam = unsigned(integer(value));
        if (auto value = doc->find("psAssetVram")) s.psVram = unsigned(integer(value));
        if (auto value = doc->find("assetOperations")) s.assetOperations = unsigned(integer(value));
        if (auto value = doc->find("assetMicros")) s.assetMicros = unsigned(integer(value));
        if (auto value = doc->find("stateBytes")) s.state = unsigned(integer(value));
        if (auto value = doc->find("psStateBytes")) s.psState = unsigned(integer(value));
        auto rules = array(doc->find("rules")), paths = array(doc->find("routes")),
             outputs = array(doc->find("outputs"));
        if (!s.valid() || !rules || !paths || paths->empty() || paths->size() > 32 || !outputs ||
            outputs->size() > 2049)
            return fail("Invalid world settings");
        for (auto& item : *rules) {
            int id = integer(item.find("id")), role = integer(item.find("role"), 3),
                state = integer(item.find("residency"), 2);
            if (id <= 0 || role < 0 || state < 0 ||
                !s.rules.emplace(id, WorldRule{WalkRole(role), Residency(state)}).second)
                return fail("Invalid world object override");
        }
        d.routes.clear();
        for (auto& item : *paths) {
            auto pts = array(item.find("points"));
            auto closed = item.find("closed");
            if (!pts || pts->size() > 128 || !closed || !closed->getIf<bool>()) return fail("Invalid waypoint list");
            auto& route = d.routes.emplace_back();
            route.closed = *closed->getIf<bool>();
            for (auto& point : *pts) {
                float x = number(point.find("x")), z = number(point.find("z"));
                if (!(std::abs(x) <= 1.e7f && std::abs(z) <= 1.e7f)) return fail("Invalid waypoint");
                const auto* level = point.find("y");
                const float y = level ? number(level) : WorldPoint::automatic;
                if (level && !(std::abs(y) <= 1.e7f)) return fail("Invalid waypoint elevation");
                route.points.push_back({x, z, y});
            }
        }
        hashes.clear();
        for (auto& item : *outputs) {
            auto hash = item.getIf<std::string>();
            if (!hash || hash->size() != 16) return fail("Invalid generated file fingerprint");
            hashes.push_back(*hash);
        }
        return d;
    }
};

struct Output {
    static Alpha::Json::Object forecast(const WorldBake& bake, const WorldDependencies& files) {
        auto target = [&](bool disc, std::uint64_t ram, std::uint64_t vram) {
            const auto chunks = bake.forecast(0, disc);
            return Alpha::Json::Object{{"one", std::int64_t(chunks.index) + chunks.largest},
                                       {"peak", std::int64_t(chunks.peak)},
                                       {"ram", std::int64_t(ram)}, {"vram", std::int64_t(vram)}};
        };
        return {{"desktop", target(false, files.largestRam, files.largestVram)},
                {"ps1", target(true, files.largestPsRam, files.largestPsVram)}};
    }
    // Re-open the map owned by this scene instead of silently creating a
    // second streaming controller with a conflicting activation policy.
    static Result<std::filesystem::path> linked(const std::filesystem::path& root, std::string_view scene) {
        auto folder = root / "assets/worlds";
        std::error_code ec;
        std::filesystem::path result;
        if (!std::filesystem::exists(folder, ec) && !ec) return result;
        std::filesystem::directory_iterator it(folder, ec);
        for (; !ec && it != std::filesystem::directory_iterator{}; it.increment(ec)) {
            auto path = it->path();
            if (!path.filename().generic_string().ends_with(".world.json")) continue;
            if (!ProjectChanges::inside(root, path) || it->file_size(ec) > 1024 * 1024 || ec)
                return fail("Invalid world file in assets/worlds");
            auto bytes = Editor::project.files().read(path);
            if (!bytes) return fail(bytes.error());
            if (bytes->size() > 1024 * 1024) return fail("Oversized world file in assets/worlds");
            auto json = Alpha::Json::Codec{}.parse(*bytes);
            auto name = json ? json->find("scene") : nullptr;
            if (!name || !name->getIf<std::string>()) return fail("Invalid world file " + path.filename().string());
            if (*name->getIf<std::string>() != scene) continue;
            if (!result.empty()) return fail("More than one world targets this scene");
            result = path;
        }
        if (ec) return fail("Cannot inspect assets/worlds");
        return result;
    }
    static std::string number(float x) {
        char text[48]{};
        auto end = std::to_chars(text, text + sizeof text, x, std::chars_format::general, 5).ptr;
        return {text, end};
    }
    static std::string literal(float x) {
        char text[48]{};
        auto end = std::to_chars(text, text + sizeof text, x).ptr;
        std::string result(text, end);
        if (result.find_first_of(".eE") == std::string::npos) result += ".0";
        return result + "f";
    }
    static std::string point(Vec3 v) { return "{" + literal(v.x) + "," + literal(v.y) + "," + literal(v.z) + "}"; }
    static std::string quoted(const std::string& name) {
        std::string text = "\"";
        for (unsigned char c : name) {
            if (c >= 32 && c < 127 && c != '\\' && c != '"')
                text += char(c);
            else {
                text += '\\';
                text += char('0' + (c >> 6));
                text += char('0' + ((c >> 3) & 7));
                text += char('0' + (c & 7));
            }
        }
        return text + "\"";
    }
    static std::string path(const std::string& name, unsigned i) {
        return "worlds/" + name + "/chunk-" + std::to_string(i) + ".bin";
    }
    static Result<std::string> manifest(const std::string& name, const Draft& draft, const WorldBake& bake,
                                        const WorldDependencies& files = {}) {
        if (name.empty() || name.size() > 32 || name.front() < 'A' || name.front() > 'Z' ||
            name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") != name.npos ||
            name.contains("__"))
            return fail("World name must start with A-Z and use a short C++ identifier");
        if (bake.regions.empty()) return fail("Cannot export an empty world");
        std::string out = "// AlphaEngine world v1\n";
        out += "// AlphaEngine world interests v1\n";
        if (!files.assets.empty()) out += "// AlphaEngine world assets v1\n";
        out += "#pragma once\n#include <Alpha/Engine/WorldAssets.hpp>\n";
        out += "namespace Gameplay::Worlds::" + name + " {\n";
        out += "inline constexpr char scene[] = " + quoted(draft.scene) + ";\n";
        out += "inline constexpr bool flat = " + std::string(draft.flat ? "true" : "false") + ";\n";
        out += "inline constexpr unsigned focusId = " + std::to_string(bake.focusId) + ";\n";
        if (bake.interests.empty()) out += "inline constexpr std::span<const unsigned> interests{};\n";
        else {
            out += "inline constexpr unsigned interests[]{";
            for (auto id : bake.interests) out += std::to_string(id) + ",";
            out += "};\n";
        }
        out += "inline constexpr unsigned stateBudget = Alpha::Engine::WorldAssetPlan::budget(" +
               std::to_string(draft.settings.state) + "," + std::to_string(draft.settings.psState) + ");\n";
        out += "inline constexpr Alpha::Engine::Vec3 fallback = " + point(bake.fallback) + ";\n";
        out += "inline constexpr unsigned requested = " + std::to_string(draft.settings.budget) + ";\n";
        out +=
            "inline constexpr unsigned budget = requested < Alpha::Engine::GameLimits::streamBytes ? requested : Alpha::Engine::GameLimits::streamBytes;\n";
        out += "inline constexpr Alpha::Engine::WorldRegion regions[]{\n";
        std::string ids, offsets = "0,";
        unsigned count = 0;
        for (unsigned i = 0; i < bake.regions.size(); ++i) {
            const auto& region = bake.regions[i];
            out += "    {\"" + path(name, i) + "\"," + point(region.center) + "," + literal(region.load) + "," +
                   literal(region.keep) + "},\n";
            for (auto id : region.objects) ids += std::to_string(id) + ",";
            count += unsigned(region.objects.size());
            offsets += std::to_string(count) + ",";
        }
        out += "};\ninline constexpr unsigned offsets[]{" + offsets + "};\n";
        if (count) out += "inline constexpr unsigned ids[]{" + ids + "};\n";
        out += "inline constexpr std::span<const unsigned> managed{" + std::string(count ? "ids" : "") + "};\n";
        if (!files.assets.empty()) {
            if (files.regions.size() != bake.regions.size()) return fail("Rebuild world dependencies");
            out += "inline constexpr Alpha::Engine::WorldAsset resources[]{\n";
            for (const auto& a : files.assets)
                out += "    {" + quoted(a.path) +
                       ",Alpha::Engine::WorldAssetKind::" + (a.texture ? "Texture," : a.detail ? "Detail," : "Model,") +
                       std::to_string(a.bytes) + "},\n";
            out += "};\ninline constexpr unsigned keys[]{";
            std::string ends = "0,";
            unsigned n{};
            for (auto& list : files.regions) {
                for (auto key : list)
                    out += std::to_string(key) + ",";
                n += unsigned(list.size());
                ends += std::to_string(n) + ",";
            }
            out += "};\ninline constexpr unsigned ends[]{" + ends + "};\n";
            if (!files.materials.empty()) {
                out += "inline constexpr Alpha::Engine::WorldMaterialAsset materials[]{\n";
                for (const auto& [path, key] : files.materials)
                    out += "    {" + quoted(path) + "," + std::to_string(key) + "},\n";
                out += "};\n";
            }
            const auto& s = draft.settings;
            out += "inline constexpr Alpha::Engine::WorldAssetPlan assets{resources,keys,ends,\n";
            auto budget = [](unsigned desktop, unsigned ps1) {
                return "Alpha::Engine::WorldAssetPlan::budget(" + std::to_string(desktop) + "," + std::to_string(ps1) +
                       ")";
            };
            out += budget(s.ram, s.psRam) + ", " + budget(s.vram, s.psVram) + ", {" +
                   std::to_string(s.assetOperations) + "," + std::to_string(s.assetMicros) + "}" +
                   (files.materials.empty() ? "" : ",materials") + "};\n";
        }
        std::string routes;
        unsigned corners = 0;
        for (unsigned i = 0; i < draft.routes.size(); ++i) {
            auto path = WorldRouter::find(bake.grid, draft.routes[i]);
            if (!path) return fail("Route " + std::to_string(i + 1) + ". " + path.error());
            auto points = WorldRouter::corners(bake.grid, *path, draft.flat);
            if (points.empty()) {
                routes += "{},";
                continue;
            }
            if ((corners += unsigned(points.size())) > 8192) return fail("Too many route corners");
            auto key = "route" + std::to_string(i + 1);
            out += "inline constexpr Alpha::Engine::Vec3 " + key + "[]{\n";
            for (auto p : points) out += "    " + point(p) + ",\n";
            out += "};\n";
            routes += key + ",";
        }
        out += "inline constexpr std::span<const Alpha::Engine::Vec3> paths[]{" + routes + "};\n";
        out += "inline constexpr std::span<const std::span<const Alpha::Engine::Vec3>> routes{paths};\n}\n";
        return out;
    }
    static Status save(StudioDocument<Draft>& doc, const WorldBake& bake, Hashes& hashes,
                       const WorldDependencies& files = {}) {
        const auto& draft = doc.value;
        const auto& root = doc.root;
        if (doc.file.parent_path() != root / "assets/worlds") return fail("Save world documents under assets/worlds");
        auto name = doc.file.stem().stem().string();
        auto header = manifest(name, draft, bake, files);
        if (!header) return fail(header.error());
        if (header->size() > 4 * 1024 * 1024) return fail("World manifest exceeds 4 MiB");
        Hashes staged;
        std::vector<ProjectChange> writes;
        const unsigned total = unsigned(bake.regions.size()) + 1;
        for (unsigned i = 0; i < std::max(total, unsigned(hashes.size())); ++i) {
            ProjectChange change;
            change.path = i ? root / "assets" / path(name, i - 1) : root / "src/worlds" / (name + ".hpp");
            std::error_code error;
            bool exists = std::filesystem::exists(change.path, error);
            if (error) return fail("Cannot inspect world output");
            if (exists) {
                if (i >= hashes.size() || !ProjectChanges::inside(root, change.path) ||
                    std::filesystem::file_size(change.path, error) > 4 * 1024 * 1024 || error)
                    return fail("Refusing to replace unrelated file " + change.path.filename().string());
                auto bytes = Editor::project.files().read(change.path);
                if (!bytes || bytes->size() > 4 * 1024 * 1024 || AssetFingerprint::hash(*bytes) != hashes[i])
                    return fail("Generated world file was changed. Back it up before re-export");
                change.before = std::move(*bytes);
            } else
                change.kind = ProjectChange::Kind::Create;
            if (i >= total) {
                if (!exists) continue;
                change.kind = ProjectChange::Kind::Remove;
            } else {
                change.after = i ? bake.regions[i - 1].encode(i - 1, draft.settings) : std::move(*header);
                staged.push_back(AssetFingerprint::hash(change.after));
                if (change.after == change.before) continue;
            }
            writes.push_back(std::move(change));
        }
        auto encoded = draft.encode(staged, forecast(bake, files));
        if (!encoded || encoded->size() > 1024 * 1024) return fail("World document is too large");
        if (auto s = doc.commit(std::move(encoded), std::move(writes)); !s) return s;
        hashes = std::move(staged);
        return {};
    }
};
} // namespace Editor::World
