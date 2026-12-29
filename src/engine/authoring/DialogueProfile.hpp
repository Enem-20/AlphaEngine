#pragma once

#include <Alpha/Engine/SaveFile.hpp>
#include <Alpha/Json/Json.hpp>
#include <algorithm>
#include <filesystem>
#include <limits>
#include <set>

namespace Alpha::Engine::Authoring {
struct DialogueProfile {
    using Path = std::filesystem::path;
    using Value = Alpha::Json::Value;
    using Array = Alpha::Json::Array;
    static constexpr std::size_t limit = 2 * 1024 * 1024;
    std::vector<Path> locales;
    std::string entry;
    bool requireEntry{};
    unsigned sentences{}, minReplies{}, maxReplies{std::numeric_limits<unsigned>::max()};
    std::vector<std::string> actions;

    static bool accepts(const Path& path) {
        return path.extension() == ".json" && path.parent_path().filename() == "dialogues" &&
               path.parent_path().parent_path().filename() == "assets";
    }
    using Reader = Alpha::Engine::Result<std::string> (*)(const Path&);
    static Alpha::Engine::Result<DialogueProfile> load(const Path& path, Reader read = readDocumentFile) {
        using namespace Alpha::Engine;
        DialogueProfile profile;
        if (!accepts(path)) return profile;
        const auto assets = path.parent_path().parent_path();
        const auto file = assets / "dialogue.json";
        std::error_code ec;
        if (!std::filesystem::exists(file, ec) && !ec) return profile;
        if (std::filesystem::is_symlink(file, ec) || ec || std::filesystem::file_size(file, ec) > limit || ec)
            return fail("Invalid dialogue manifest");
        auto bytes = read(file);
        if (!bytes) return fail(bytes.error());
        if (bytes->size() > limit) return fail("Oversized dialogue manifest");
        if (bytes->starts_with("\xef\xbb\xbf")) bytes->erase(0, 3);
        auto manifest = Alpha::Json::Codec{}.parse(*bytes);
        if (!manifest) return fail(manifest.error());
        std::set<Path> known;
        auto group = [&](const Value& spec) -> Status {
            const auto* items = spec.find("locales");
            auto* list = items ? items->getIf<Array>() : nullptr;
            if (!list || list->empty()) return fail("Expected dialogue locale paths");
            std::vector<Path> paths;
            for (const auto& item : *list) {
                auto* ref = item.find("path");
                auto* name = (ref ? ref : &item)->getIf<std::string>();
                if (!name || name->contains('\0') || name->contains('\\')) return fail("Invalid locale path");
                Path relative(*name);
                if (relative.parent_path() != "dialogues" || relative.extension() != ".json" ||
                    !known.insert(relative).second)
                    return fail("Invalid or duplicate dialogue locale path");
                paths.push_back(assets / relative);
            }
            if (std::ranges::find(paths, path) == paths.end()) return {};
            profile.locales = std::move(paths);
            if (auto* entry = spec.find("entry")) {
                auto* id = entry->getIf<std::string>();
                if (!id || id->empty()) return fail("Invalid dialogue entry");
                profile.entry = *id;
            }
            if (auto* flag = spec.find("requireEntry")) {
                if (!flag->getIf<bool>()) return fail("Expected boolean requireEntry");
                profile.requireEntry = *flag->getIf<bool>();
            }
            auto count = [&](const char* key, unsigned& dest) {
                auto* item = spec.find(key);
                if (!item) return true;
                auto* n = item->getIf<std::int64_t>();
                if (!n || *n < 0 || *n > std::numeric_limits<unsigned>::max()) return false;
                dest = unsigned(*n);
                return true;
            };
            if (!count("sentences", profile.sentences) || !count("minReplies", profile.minReplies) ||
                !count("maxReplies", profile.maxReplies) || profile.minReplies > profile.maxReplies)
                return fail("Invalid dialogue profile limits");
            if (auto* options = spec.find("actions")) {
                auto* names = options->getIf<Array>();
                if (!names || names->empty()) return fail("Expected dialogue action names");
                for (const auto& item : *names) {
                    auto* name = item.getIf<std::string>();
                    if (!name || name->empty()) return fail("Invalid dialogue action");
                    profile.actions.push_back(*name);
                }
            }
            return {};
        };
        if (auto status = group(*manifest); !status) return fail(status.error());
        if (auto* extra = manifest->find("profiles")) {
            auto* list = extra->getIf<Array>();
            if (!list) return fail("Expected dialogue profiles");
            for (const auto& spec : *list)
                if (auto status = group(spec); !status) return fail(status.error());
        }
        return profile;
    }
};
}
