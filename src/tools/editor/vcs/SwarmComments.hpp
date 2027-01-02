#pragma once

#include "SwarmReview.hpp"
#include <Alpha/Engine/SaveFile.hpp>
#include <Alpha/Json/Json.hpp>
#include <algorithm>
#include <set>

namespace Editor::Vcs {
// Imported review pages are data only. Depot paths and comment bodies never
// become local paths, links, markup or Perforce commands.
struct SwarmComments {
    struct Entry {
        unsigned id{}, version{}, left{}, right{};
        std::string user, body, file, task;
    };
    std::vector<Entry> entries;
    static constexpr std::size_t maxBytes = 1u << 20;

    static Result<SwarmComments> decode(std::string_view bytes, std::string_view review) {
        using Alpha::Engine::fail;
        using Alpha::Json::Value;
        if (!SwarmReview::number(review) || bytes.size() > maxBytes) return fail("Invalid review or over 1 MiB");
        const auto json = Alpha::Json::Codec{}.parse(bytes);
        if (!json) return fail("Expected a Swarm comments JSON response");
        if (const auto* error = json->find("error"); error && !error->getIf<std::nullptr_t>())
            return fail("Swarm returned an error");
        const auto* data = json->find("data");
        const auto* values = (data ? data : &*json)->find("comments");
        if (!values) return fail("Swarm comments array is missing");
        const auto topic = "reviews/" + std::string(review);
        SwarmComments page;
        std::set<unsigned> seen;
        auto append = [&](const Value& item, std::string_view outer) -> Status {
            if (page.entries.size() >= 1024) return fail("At most 1024 comments per import");
            Entry entry;
            auto text = [](const Value* field, std::string& result, std::size_t limit) {
                if (!field || field->getIf<std::nullptr_t>()) return true;
                auto* value = field->getIf<std::string>();
                if (!value || value->size() > limit || value->contains('\0')) return false;
                result = *value;
                for (auto& ch : result) if (unsigned(ch) < 32 && ch != '\n') ch = ' ';
                return true;
            };
            auto number = [](const Value* field, unsigned& target) {
                if (!field || field->getIf<std::nullptr_t>()) return true;
                if (auto* n = field->getIf<std::int64_t>(); n && *n >= 0 && *n <= 2147483647) {
                    target = unsigned(*n);
                    return true;
                }
                if (auto* value = field->getIf<std::string>(); value && SwarmReview::number(*value)) {
                    std::from_chars(value->data(), value->data()+value->size(), target);
                    return true;
                }
                return false;
            };
            std::string tag;
            if (!text(item.find("topic"),tag,64) || tag != topic)
                return fail("Comments must belong to " + topic);
            if (!number(item.find("id"),entry.id) || !entry.id ||
                (!outer.empty() && std::to_string(entry.id) != outer) || !seen.insert(entry.id).second)
                return fail("Invalid or duplicate Swarm comment ID");
            if (!text(item.find("user"),entry.user,256) || entry.user.empty() ||
                !text(item.find("body"),entry.body,65536) || !item.find("body") ||
                !text(item.find("taskState"),entry.task,48))
                return fail("Invalid Swarm comment");
            if (const auto* context = item.find("context"); context && !context->getIf<std::nullptr_t>()) {
                if (auto* id = context->find("review")) {
                    unsigned value{};
                    if (!number(id,value) || std::to_string(value) != review)
                        return fail("Comment context refers to another review");
                }
                const auto* version = context->find("version");
                const bool noVersion = version && version->getIf<bool>() && !*version->getIf<bool>();
                if ((!noVersion && !number(version,entry.version)) ||
                    !number(context->find("leftLine"),entry.left) || !number(context->find("rightLine"),entry.right) ||
                    !text(context->find("file"),entry.file,4096))
                    return fail("Invalid Swarm comment location");
            }
            page.entries.push_back(std::move(entry));
            return {};
        };
        auto group = [&](const Value& value) -> Status {
            if (value.find("id")) return append(value,{});
            auto* map = value.getIf<Alpha::Json::Object>();
            if (!map) return fail("Invalid Swarm comments collection");
            for (auto& [id,item] : *map) {
                if (!SwarmReview::number(id)) return fail("Invalid Swarm comment ID");
                if (auto s = append(item,id); !s) return s;
            }
            return {};
        };
        if (auto* array = values->getIf<Alpha::Json::Array>()) {
            for (const auto& item : *array)
                if (auto s = group(item); !s) return fail(s.error());
        } else if (auto s = group(*values); !s) return fail(s.error());
        std::ranges::sort(page.entries,{},&Entry::id);
        return page;
    }
    static Result<SwarmComments> read(const std::filesystem::path& root, std::string_view review) {
        namespace fs = std::filesystem;
        if (!SwarmReview::number(review)) return Alpha::Engine::fail("Invalid review number");
        const auto file = root / "build/reviews" / (std::string(review) + ".json");
        std::error_code ec;
        if (fs::canonical(file,ec) != file || ec || !fs::is_regular_file(file,ec) ||
            fs::file_size(file,ec) > maxBytes || ec)
            return Alpha::Engine::fail("Expected a regular project file up to 1 MiB");
        auto bytes = Alpha::Engine::readDocumentFile(file);
        if (!bytes) return Alpha::Engine::fail("Could not read comments file");
        return decode(*bytes,review);
    }
};
}
