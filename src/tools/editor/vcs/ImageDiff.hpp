#pragma once
#include "Surface.hpp"
#include <filesystem>
#include <memory>
#include <string_view>

namespace Editor::Vcs {
class ImageDiff {
    struct View;
    std::unique_ptr<View> view_;

  public:
    ImageDiff();
    ~ImageDiff();
    ImageDiff(ImageDiff&&) noexcept;
    ImageDiff& operator=(ImageDiff&&) noexcept;
    static bool supports(const std::filesystem::path&);
    [[nodiscard]] Status load(const std::filesystem::path&, std::string_view before, std::string_view after);
    void draw(Surface&, GameFrame&, Box);
    struct Stats {
        unsigned width{}, height{}, changed{}, total{}, removed{}, added{};
        unsigned modified() const { return changed - removed - added; }
    };
    Stats stats() const;
};
} // namespace Editor::Vcs
