#pragma once

#include "TextDiff.hpp"
#include "ImageDiff.hpp"
#include "ModelDiff.hpp"
#include <variant>

namespace Editor::Vcs {
class DiffView {
    // Text and binary inspectors reference slices of the original revisions.
    std::array<std::string, 2> source_;
    std::variant<TextDiff, ImageDiff, ModelDiff> view_;
    std::string warning_, sizes_;

  public:
    DiffView() = default;
    DiffView(const DiffView&) = delete;
    DiffView& operator=(const DiffView&) = delete;
    void load(const std::filesystem::path& file, std::string a, std::string b);
    void draw(Surface& ui, GameFrame& frame, Box area);
    const auto& sizes() const { return sizes_; }
    const auto& warning() const { return warning_; }
};
int externalDiff(int argc, char** argv);
} // namespace Editor::Vcs
