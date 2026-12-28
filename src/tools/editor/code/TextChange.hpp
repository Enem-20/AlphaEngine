#pragma once
#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace Editor {
// Ordered, non-overlapping edits in the original document's byte coordinates.
// Gaps are unchanged in both directions, even when replacement lengths differ.
struct TextChange {
    struct Run { std::size_t gap, removed, inserted; };
    std::size_t pos{};
    std::string before, after;
    std::vector<Run> runs;
    std::size_t gaps{};

    std::size_t retainedBytes() const {
        return before.capacity() + after.capacity() + runs.capacity() * sizeof(Run);
    }
    bool empty() const { return before.empty() && after.empty(); }
    void add(std::string_view source, std::size_t start, std::size_t count, std::string_view value) {
        const auto old = source.substr(start, count);
        if (old == value) return;
        if (empty()) pos = start;
        const auto end = pos + before.size() + gaps;
        const auto gap = start - end;
        if (gap > sizeof(Run) / 2) {
            if (runs.empty()) runs.push_back({0, before.size(), after.size()});
            runs.push_back({gap, count, value.size()});
            gaps += gap;
        } else {
            // Adjacent matches cost less to merge than a run per match.
            const auto bridge = source.substr(end, gap);
            before += bridge;
            after += bridge;
            if (!runs.empty()) {
                runs.back().removed += count + gap;
                runs.back().inserted += value.size() + gap;
            }
        }
        before += old;
        after += value;
    }
    void replay(std::string_view source, bool forward, auto&& replace) const {
        const auto& from = forward ? before : after;
        const auto& to = forward ? after : before;
        if (runs.empty()) return replace(pos, from.size(), to);
        // Apply a few equal-size changes in place. For many resizes copy the range once.
        if (runs.size() <= 8 && std::ranges::all_of(runs, [](auto r) { return r.removed == r.inserted; })) {
            auto at = pos;
            std::size_t offset{};
            for (auto run : runs) {
                at += run.gap;
                replace(at, run.removed, std::string_view(to).substr(offset, run.inserted));
                at += run.removed;
                offset += run.inserted;
            }
            return;
        }
        std::string result;
        result.reserve(to.size() + gaps);
        std::size_t at = pos, offset{};
        for (auto run : runs) {
            const auto added = forward ? run.inserted : run.removed;
            result.append(source, at, run.gap);
            result.append(to, offset, added);
            at += run.gap + (forward ? run.removed : run.inserted);
            offset += added;
        }
        replace(pos, from.size() + gaps, result);
    }
};
}
