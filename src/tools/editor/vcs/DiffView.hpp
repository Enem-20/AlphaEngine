#pragma once

#include "TextDiff.hpp"
#include "ImageDiff.hpp"
#include "ModelDiff.hpp"
#include "SceneMerge.hpp"
#include <memory>
#include <variant>

namespace Editor::Vcs {
class DiffView {
    // Text and binary inspectors reference slices of the original revisions.
    std::array<std::string, 2> source_;
    std::variant<TextDiff, ImageDiff, ModelDiff> view_;
    std::string warning_, sizes_;
    std::optional<SceneMerge> scene_;
    struct TextPlan;
    std::unique_ptr<TextPlan> text_;
    std::filesystem::path output_;
    std::string message_;
    int first_{};
    bool raw_{}, saved_{}, json_{};
    void properties(Surface&, Box);
    void textMerge(Surface&, Box);

  public:
    DiffView();
    ~DiffView();
    DiffView(const DiffView&) = delete;
    DiffView& operator=(const DiffView&) = delete;
    void load(const std::filesystem::path& file, std::string a, std::string b);
    bool merge(std::string_view base, const std::filesystem::path& output);
    bool saved() const { return saved_; }
    void draw(Surface& ui, GameFrame& frame, Box area);
    const auto& sizes() const { return sizes_; }
    const auto& warning() const { return warning_; }
};
int externalDiff(int argc, char** argv);
} // namespace Editor::Vcs
