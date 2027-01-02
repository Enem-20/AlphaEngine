#pragma once
#include "Surface.hpp"
#include "TextDiffFields.hpp"
#include <array>
#include <span>
#include <string_view>

namespace Editor::Vcs {
// Owns offsets only. The immutable revision contents stay with the comparison.
class TextDiff {
    friend class TextMerge;
    struct Pair {
        int a{}, b{};
        unsigned offset{};
        unsigned char fields{};
        bool changed{};
    };
    struct Checkpoint {
        int row, column, byte;
    };
    std::array<std::string_view, 2> data_;
    std::array<std::vector<std::string_view>, 2> lines_;
    std::array<std::vector<Checkpoint>, 2> offsets_;
    std::vector<Pair> rows_;
    std::vector<diff_fields::Change> marks_;
    std::vector<int> hunks_;
    int first_{}, column_{}, columns_{}, added_{}, removed_{}, active_{-1};
    bool bytes_{};
    void split(bool measure = true);
    void align();
    void highlight();
    void changed(int a, int endA, int b, int endB);
    std::string line(int side, int index, int width) const;

    // Byte offsets in the ancestor, including the exact line terminators.
    // Replacement views borrow their storage from the supplied revision.
    struct Edit {
        std::size_t begin{}, end{};
        unsigned line{};
        std::string_view replacement;
    };
    static bool mergeable(std::string_view bytes);
    static std::vector<Edit> edits(std::string_view ancestor, std::string_view revision);
  public:
    void load(std::string_view a, std::string_view b);
    void draw(Surface&, Box);
    bool binary() const { return bytes_; }
    auto hunks() const { return hunks_.size(); }
    int added() const { return added_; }
    int removed() const { return removed_; }
    std::span<const diff_fields::Change> changes(size_t row) const {
        if (row >= rows_.size()) return {};
        const auto& p = rows_[row];
        return std::span(marks_).subspan(p.offset, p.fields);
    }
};
} // namespace Editor::Vcs
