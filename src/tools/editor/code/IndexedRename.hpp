#pragma once

#include "CrossIndex.hpp"
#include "LspServers.hpp"
#include <ranges>

namespace Editor {
struct IndexedRename {
    using Hit = SymbolSource::Hit;
    std::vector<LspEdit> edits;
    std::optional<LspLocation> declaration;

    static bool supported(const Hit& hit) {
        return hit.kind == "Widget" || hit.kind == "Screen" || hit.kind == "Component" ||
               hit.kind == "Component field" || hit.kind == "Shader parameter";
    }
    Alpha::Engine::Status prepare(const CrossIndex& index, const Hit& hit, std::string_view name) {
        using Alpha::Engine::fail;
        if (index.limited) return fail("Project symbol index exceeds its memory limit");
        if (!supported(hit)) return fail("Rename this asset from the Project view");
        if (name.empty() || name == hit.name || name.size() > 256 ||
            std::isdigit(static_cast<unsigned char>(name.front())) ||
            !std::ranges::all_of(name, [](unsigned char c) { return c >= 128 || c == '_' || std::isalnum(c); }))
            return fail("Expected a new identifier");
        if (index.contains(hit.kind, hit.scope, name)) return fail("Name already used in this scope");
        auto defs = index.locations(hit, LspAction::Definition);
        if (defs.size() != 1) return fail("Rename needs one unambiguous definition");
        if (hit.kind == "Component" || hit.kind == "Component field" || hit.kind == "Shader parameter")
            declaration = std::move(defs.front());
        auto locations = index.locations(hit, LspAction::References);
        if (locations.empty() || locations.size() > 16384) return fail("Invalid reference count");
        edits.reserve(locations.size());
        for (auto& location : locations)
            edits.push_back({std::move(location.path), location.range, std::string(name)});
        return {};
    }
    Alpha::Engine::Status merge(const CrossIndex* index, std::string_view original, std::string_view replacement,
                                std::vector<LspEdit>& native) {
        using Alpha::Engine::fail;
        if (native.empty() && (declaration || edits.empty())) return fail("No safe native rename available");
        if (edits.empty() && index) {
            for (const auto& edit : native) {
                auto* hit = index->declaration(edit);
                if (!hit || !supported(*hit) || hit->name != original) continue;
                if (declaration) return fail("Rename matched multiple project symbols");
                if (auto status = prepare(*index, *hit, replacement); !status) return status;
            }
        }
        bool verified = !declaration;
        for (const auto& edit : native) {
            if (edit.text != replacement || lspLanguage(edit.path) == LspLanguage::None)
                return fail("Unexpected native rename edit");
            if (declaration && edit.path == declaration->path && edit.range.start == declaration->range.start &&
                edit.range.end == declaration->range.end) verified = true;
        }
        if (!verified) return fail("Language server did not confirm the indexed declaration");
        if (edits.empty()) return {};
        if (native.empty()) {
            native = std::move(edits);
            return {};
        }
        native.append_range(std::move(edits) | std::views::as_rvalue);
        auto key = [](const LspEdit& edit) { return std::tie(edit.path, edit.range.start, edit.range.end); };
        std::ranges::sort(native, {}, key);
        auto extra = std::ranges::unique(native, {}, key);
        native.erase(extra.begin(), extra.end());
        return {};
    }
};
}
