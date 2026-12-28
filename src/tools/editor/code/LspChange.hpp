#pragma once

#include "LspTypes.hpp"
#include "TextChange.hpp"
#include <Alpha/Engine/SaveFile.hpp>

namespace Editor {
struct LspChange {
    using Edits = std::vector<const LspEdit*>;
    TextChange change;
    std::size_t cursor{}, anchor{};

    Alpha::Engine::Status prepare(std::string_view source, Edits& edits, std::string_view oldName = {}) {
        const auto initialCursor = cursor, initialAnchor = anchor;
        std::stable_sort(edits.begin(), edits.end(), [](auto* a, auto* b) {
            if (a->range.start != b->range.start) return a->range.start < b->range.start;
            return a->range.end < b->range.end;
        });
        LspPosition previous{};
        std::size_t end{}, updated{};
        auto advance = [&](LspPosition to) -> std::optional<std::size_t> {
            if (to < previous) return {};
            LspPosition offset{to.line - previous.line, to.character};
            if (to.line == previous.line) offset.character -= previous.character;
            auto bytes = lspOffset(source.substr(end), offset);
            if (!bytes) return {};
            previous = to;
            end += *bytes;
            return end;
        };
        for (const auto* edit : edits) {
            const auto last = end;
            const auto first = advance(edit->range.start);
            if (!first || !advance(edit->range.end)) return Alpha::Engine::fail("Invalid or overlapping edit ranges");
            if (!oldName.empty() && source.substr(*first, end - *first) != oldName)
                return Alpha::Engine::fail("Rename source changed");
            if (edit->text.contains('\0')) return Alpha::Engine::fail("Invalid replacement text");
            auto value = edit->text;
            std::erase(value, '\r');
            updated += *first - last;
            auto moved = [&](std::size_t at, std::size_t& mapped) {
                if (at < *first) return;
                auto prefix = at < end ? std::min(at - *first, value.size()) : value.size();
                while (prefix && prefix < value.size() && (value[prefix] & 0xc0) == 0x80) --prefix;
                mapped = updated + prefix + (at > end ? at - end : 0);
            };
            moved(initialCursor, cursor);
            moved(initialAnchor, anchor);
            change.add(source, *first, end - *first, value);
            updated += value.size();
        }
        if (updated + source.size() - end > 2 * 1024 * 1024)
            return Alpha::Engine::fail("Edited document exceeds 2 MiB");
        return {};
    }
};
}
