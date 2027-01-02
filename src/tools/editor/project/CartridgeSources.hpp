#pragma once
#include "GameBuildPlan.hpp"

namespace Editor {
// Discovery is a snapshot taken when opening Releases. Existing entries keep
// their order because it can affect systems with the same priority.
class CartridgeSources {
    using Path = std::filesystem::path;
    using Status = Alpha::Engine::Status;
    using Names = std::vector<std::string>;
    using Array = Alpha::Json::Array;
    using Object = Alpha::Json::Object;
    Path file_;
    std::optional<std::string> original_;
    Object document_;

    static bool list(const Alpha::Json::Value& doc, const char* key, Names& names) {
        auto* entry = doc.find(key);
        if (!entry) return true;
        auto* items = entry->getIf<Array>();
        if (!items) return false;
        for (const auto& item : *items) {
            auto* name = item.getIf<std::string>();
            if (!name || name->empty() || std::ranges::contains(names, *name)) return false;
            names.push_back(*name);
        }
        return true;
    }

    Status discover(Alpha::Json::Value doc) {
        using namespace Alpha::Engine;
        Names omitted;
        if (!doc.getIf<Object>() || !list(doc, "omitted", omitted))
            return fail("Invalid game.megadrive.json");
        for (bool system : {false, true}) {
            auto section = system ? "systems" : "components";
            Names selected;
            if (!list(doc, section, selected)) return fail("Invalid list of " + std::string(section));
            auto directory = file_.parent_path() / "src" / section;
            std::set<std::string> headers;
            std::error_code ec;
            std::filesystem::directory_iterator it(directory, ec), end;
            if (ec == std::errc::no_such_file_or_directory) ec.clear();
            for (; !ec && it != end; it.increment(ec)) {
                const auto& path = it->path();
                if (path.extension() != ".hpp" || !std::filesystem::is_regular_file(it->symlink_status(ec))) continue;
                auto bytes = path.stem().generic_u8string();
                std::string name(bytes.begin(), bytes.end());
                constexpr std::string_view letters = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_";
                if (!name.empty() && letters.contains(name.front()) &&
                    name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789") == name.npos)
                    headers.insert(std::move(name));
            }
            if (ec) return fail("Cannot read " + directory.string());
            for (const auto& name : selected) {
                if (std::ranges::contains(omitted, name)) return fail("Conflicting omitted / " + name);
                rows.push_back({name, system, true, true, false, !headers.erase(name)});
            }
            for (const auto& name : headers)
                rows.push_back({name, system, false, false, std::ranges::contains(omitted, name), false});
        }
        document_ = std::move(*doc.getIf<Object>());
        return {};
    }

public:
    struct Row {
        std::string name;
        bool system, enabled, original, omitted, missing;
    };
    std::vector<Row> rows;
    std::string error;
    bool active() const { return !file_.empty(); }
    void open(const Path& path) {
        if (!GameBuildPlan::file(path)) return;
        file_ = path;
        auto source = project.files().read(path);
        if (!source) { error = source.error(); return; }
        original_ = std::move(*source);
        auto doc = Alpha::Json::Codec{}.parse(*original_);
        if (!doc) { error = doc.error(); return; }
        if (auto s = discover(std::move(*doc)); !s) error = s.error();
    }
    Status stage(const Path& path, Object config) {
        CartridgeSources draft;
        draft.file_ = path;
        if (auto result = draft.discover(std::move(config)); !result) return result;
        *this = std::move(draft);
        return {};
    }
    Status save() {
        using namespace Alpha::Engine;
        if (!active() || !error.empty()) return {};
        bool changed = !original_;
        Object updated = document_;
        for (bool system : {false, true}) {
            if (std::ranges::none_of(rows, [=](const Row& r) {
                    return r.system == system && r.enabled != r.original;
                })) continue;
            Array names;
            for (const auto& row : rows) if (row.system == system && row.enabled) names.emplace_back(row.name);
            updated[system ? "systems" : "components"] = std::move(names);
            changed = true;
        }
        if (!changed) return {};
        const auto& files = project.files();
        if (original_) {
            auto disk = files.read(file_);
            if (!disk || *disk != *original_) return fail("game.megadrive.json changed on disk. Reopen Platforms.");
            if (!files.editable(file_)) return fail("Check out game.megadrive.json first");
        }
        auto json = Alpha::Json::Codec{}.serialize(updated);
        if (!json) return fail(json.error());
        json->push_back('\n');
        if (auto s = original_ ? files.write(file_, *original_, *json) : createDocumentFile(file_, *json); !s) return s;
        original_ = std::move(*json);
        document_ = std::move(updated);
        for (auto& row : rows) row.original = row.enabled;
        return {};
    }
};
}
