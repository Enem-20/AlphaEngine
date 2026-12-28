#pragma once
#include "Surface.hpp"
#include <array>
#include <string_view>

namespace Editor::Vcs {
// Owns offsets only. The immutable revision contents stay with the comparison.
class TextDiff {
    struct Pair {
        int a{}, b{};
        bool changed{};
    };
    std::array<std::string_view, 2> data_;
    std::array<std::vector<std::string_view>, 2> lines_;
    std::vector<Pair> rows_;
    std::vector<int> hunks_;
    int first_{}, column_{}, columns_{}, added_{}, removed_{};
    bool bytes_{};
    void split();
    void align();
    void changed(int a, int endA, int b, int endB);
    std::string line(int side, int index) const;

  public:
    void load(std::string_view a, std::string_view b);
    void draw(Surface&, Box);
    bool binary() const { return bytes_; }
    auto hunks() const { return hunks_.size(); }
    int added() const { return added_; }
    int removed() const { return removed_; }
};
} // namespace Editor::Vcs
