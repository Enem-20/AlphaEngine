#pragma once

#include "CodeDocument.hpp"
#include "LspClient.hpp"
#include <chrono>

namespace Editor {
class CodeInlays {
    using Clock = std::chrono::steady_clock;
    struct Row {
        int line, column;
        std::string label;
    };
    std::vector<Row> rows_;
    Clock::time_point due_{};
    int first_{}, stop_{};
    bool enabled_{true};

  public:
    bool enabled() const { return enabled_; }
    void clear() {
        rows_.clear();
        first_ = stop_ = 0;
        due_ = {};
    }
    void toggle(LspClient& client) {
        client.cancel(LspAction::Inlay);
        enabled_ = !enabled_;
        clear();
    }
    void request(LspClient& client, const CodeDocument& doc, int first, int last) {
        if (client.takeHintRefresh()) first_ = stop_ = 0;
        if (!enabled_ || !client.supports(LspAction::Inlay) || (first >= first_ && last < stop_)) return;
        const auto now = Clock::now();
        if (due_ == Clock::time_point{}) due_ = now + std::chrono::milliseconds(175);
        if (now < due_) return;
        first_ = std::max(0, first - 16);
        stop_ = std::min(doc.lineCount(), last + 17);
        LspPosition end{unsigned(stop_), 0};
        if (stop_ == doc.lineCount()) {
            const auto tail = std::string_view(doc.text).substr(doc.lineStart(stop_ - 1));
            end = {unsigned(stop_ - 1), lspPosition(tail, tail.size()).character};
        }
        client.request(LspAction::Inlay, {unsigned(first_), 0}, {}, end);
        due_ = {};
    }
    void receive(const CodeDocument& doc, std::span<const TypeHint> hints) {
        rows_.clear();
        int previous = -1;
        std::size_t offset{};
        unsigned column{};
        const auto text = std::string_view(doc.text);
        for (const auto& hint : hints) {
            if (hint.at.line >= unsigned(doc.lineCount()) || !enabled_) continue;
            const int row = int(hint.at.line);
            if (row != previous) {
                previous = row;
                offset = doc.lineStart(row);
                column = 0;
            }
            if (hint.at.character < column) continue;
            auto at = lspOffset(text.substr(offset), {0, hint.at.character - column});
            if (!at) continue;
            offset += *at;
            column = hint.at.character;
            auto from = offset;
            while (from && offset - from < 96 && (CodeDocument::word(text[from - 1]) ||
                   static_cast<unsigned char>(text[from - 1]) >= 128)) --from;
            if (rows_.empty() || rows_.back().line != row)
                rows_.push_back({row, doc.column(doc.lineEnd(row)), {}});
            auto& label = rows_.back().label;
            if (label.size() > 256) continue;
            if (!label.empty()) label += "    ";
            if (from < offset && offset - from < 96) {
                label.append(text.substr(from, offset - from));
                if (!hint.label.starts_with(':')) label += ": ";
            }
            label += hint.label;
        }
    }
    auto from(int row) const {
        auto rows = std::span(rows_);
        if (rows.empty() || row > rows.back().line) return rows.last(0);
        return rows.subspan(std::ranges::lower_bound(rows, row, {}, &Row::line) - rows.begin());
    }
    std::string_view line(int row) const {
        auto rows = from(row);
        return rows.empty() || rows.front().line != row ? std::string_view{} : std::string_view(rows.front().label);
    }
};
}
