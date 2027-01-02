#pragma once
#include "MegaDriveProfile.hpp"
#include "Surface.hpp"

namespace Editor {
class MegaDriveInspector {
    MegaDriveProfile profile_;
    MegaDriveReport report_;
    struct Row {
        std::string label;
        unsigned color{};
        int index{-1};
    };
    std::vector<Row> rows_, budgets_;
    int page_{-1}, first_{}, selection_{-2};
    std::uint64_t revision_{};
    bool open_{}, preview_{};
    std::string caption_, hint_;
    unsigned hintColor_{};

    void describe(const Scene&, int selected);
    void readBudgets(const std::filesystem::path&);
public:
    explicit MegaDriveInspector(MegaDriveProfile profile) : profile_(std::move(profile)) {}
    static std::unique_ptr<MegaDriveInspector> open(const EditorProject&);
    bool expanded() const { return open_; }
    bool draw(Surface&, Document&, int x, int width, bool preview, int& selected);
    void badge(Surface&, Box, std::string_view type) const;
    const MegaDriveReport& report() const { return report_; }
};
}
