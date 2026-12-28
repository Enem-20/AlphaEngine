#pragma once

#include "CodeDocument.hpp"
#include "CrossSymbols.hpp"
#include <ranges>

namespace Editor {

// Queue only the location, never the document or a reference to a mutable index.
// A keystroke or a change of document invalidates the request.
class SymbolNavigation {
    struct Request {
        std::filesystem::path path;
        unsigned revision;
        std::size_t cursor;
        LspAction action;
    };
    std::optional<Request> pending_;
    CrossSymbols& symbols_;

  public:
    explicit SymbolNavigation(CrossSymbols& symbols) : symbols_(symbols) {}
    void cancel() { pending_.reset(); }
    bool pending() const { return pending_.has_value(); }
    auto atCaret(const CodeDocument& doc) const {
        auto hit = symbols_.at(doc, doc.cursor);
        if (!hit && doc.cursor) hit = symbols_.at(doc, doc.cursor - 1);
        return hit;
    }
    static void merge(std::vector<LspLocation>& targets, std::vector<LspLocation> more) {
        auto key = [](const LspLocation& location) {
            return std::tie(location.path, location.range.start);
        };
        targets.append_range(std::move(more) | std::views::as_rvalue);
        std::ranges::sort(targets, {}, key);
        auto duplicates = std::ranges::unique(targets, {}, key);
        targets.erase(duplicates.begin(), duplicates.end());
    }
    void request(const CodeDocument& doc, LspAction action) {
        pending_ = Request{doc.path, doc.history().head(), doc.cursor, action};
    }
    void poll(const CodeDocument& doc, auto&& found, auto&& native) {
        if (!pending_) return;
        if (pending_->revision != doc.history().head() || pending_->cursor != doc.cursor ||
            pending_->path != doc.path) return cancel();
        auto hit = atCaret(doc);
        if (!hit && symbols_.busy()) return;
        const auto action = pending_->action;
        cancel();
        if (!hit) return native(action);
        // A native identifier can have additional references known only to
        // the server. String literals, by contrast, have engine-level meaning.
        const bool identifier = !doc.isJson() && doc.lexicalColor(hit->begin) != Palette::codeString;
        found(action, symbols_.locations(*hit, action), identifier);
    }
};
}
