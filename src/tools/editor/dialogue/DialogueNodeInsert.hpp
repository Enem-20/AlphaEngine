#pragma once

#include <Alpha/Engine/Authoring/DialogueGraphData.hpp>
#include "TextChange.hpp"
#include <optional>

namespace Editor {

// Stage both SDK edits without touching the document. The intervening text
// stays out of the menu and undo history even in a large localized graph.
struct DialogueNodeInsert {
    using Data = Alpha::Engine::Authoring::DialogueGraphData;
    std::string name;
    TextChange change;

    static std::optional<DialogueNodeInsert> prepare(const Data& graph, const std::string& text, int source,
                                                      const Data::Output& output, bool alternate) {
        using namespace Alpha::Engine::Authoring;
        if (alternate && (output.automatic || !graph.ids.contains(output.target))) return {};
        const auto& route = alternate ? output.alternate : output.target;
        auto draft = graph.newNode(source, graph.ids.contains(route) ? std::string_view(route) : std::string_view{},
                                    alternate ? std::string_view{} : std::string_view(output.action));
        if (!draft) return {};
        DialogueNodeInsert result{std::move(draft->name), {}};
        const auto replace = [&](auto begin, auto end, const std::string& bytes) {
            result.change.add(text, begin, end - begin, bytes);
        };
        graph.connect(TextEdit{text, replace}, output, result.name, alternate);
        if (result.change.empty()) return {};
        result.change.add(text, graph.nodes.back().range.end, 0, draft->item);
        if (text.size() - result.change.before.size() + result.change.after.size() > DialogueProfile::limit)
            return {};
        return result;
    }
};
}
