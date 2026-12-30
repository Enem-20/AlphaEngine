#pragma once

#include "DialogueGraphLayout.hpp"
#include <span>
#include <utility>
#include <vector>

namespace Editor {

// Layout belongs to the editor, not to the localized dialogue source. Store
// only the affected positions and replay them against the same JSON revision.
class DialogueNodeMoves {
    using Point = DialogueGraphLayout::Position;
    struct Change {
        int node;
        Point before, after;
        bool wasPinned;
    };
    struct Move {
        unsigned revision;
        std::vector<Change> changes;
    };
    std::vector<Change> pending_;
    std::vector<Move> history_;
    std::size_t cursor_{}, retained_{};

    static void apply(const Move& move, bool forward, const auto& nodes,
                      std::span<Point> positions, DialogueGraphLayout& layout) {
        for (const auto& item : move.changes) {
            const auto& name = nodes[item.node].name.text;
            const auto point = positions[item.node] = forward ? item.after : item.before;
            if (forward || item.wasPinned) layout.set(name, point);
            else layout.reset(name);
        }
    }

  public:
    void begin(std::span<const int> ids, const auto& nodes, std::span<const Point> positions,
               const DialogueGraphLayout& layout) {
        pending_.clear();
        pending_.reserve(ids.size());
        for (int i : ids) {
            Point previous;
            pending_.push_back({i, positions[i], positions[i], layout.apply(nodes[i].name.text, previous)});
        }
    }
    void preview(std::span<Point> positions, float x, float y) {
        for (auto& item : pending_) {
            item.after = {item.before.x + x, item.before.y + y};
            positions[item.node] = item.after;
        }
    }
    void cancel(std::span<Point> positions) {
        for (const auto& item : pending_) positions[item.node] = item.before;
        pending_.clear();
    }
    bool commit(unsigned revision, const auto& nodes, std::span<Point> positions,
                DialogueGraphLayout& layout) {
        if (pending_.empty()) return false;
        const auto& first = pending_.front();
        if (first.before.x == first.after.x && first.before.y == first.after.y) {
            cancel(positions);
            return false;
        }
        while (history_.size() > cursor_) {
            retained_ -= history_.back().changes.size();
            history_.pop_back();
        }
        retained_ += pending_.size();
        history_.push_back({revision, std::exchange(pending_, {})});
        while (history_.size() > 1 && (history_.size() > 128 || retained_ > 16384)) {
            retained_ -= history_.front().changes.size();
            history_.erase(history_.begin());
        }
        cursor_ = history_.size();
        apply(history_.back(), true, nodes, positions, layout);
        return true;
    }
    bool restore(bool redo, unsigned revision, const auto& nodes, std::span<Point> positions,
                 DialogueGraphLayout& layout) {
        if (redo ? cursor_ == history_.size() : !cursor_) return false;
        const auto& move = history_[redo ? cursor_ : cursor_ - 1];
        if (move.revision != revision) return false;
        apply(move, redo, nodes, positions, layout);
        cursor_ = redo ? cursor_ + 1 : cursor_ - 1;
        return true;
    }
};
}
