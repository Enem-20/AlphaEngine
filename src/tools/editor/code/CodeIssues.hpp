#pragma once
#include "CodeDiagnostics.hpp"
#include "LspTypes.hpp"
#include "Surface.hpp"
#include <span>

namespace Editor {
class CodeIssues {
    bool open_{};
    int first_{};

  public:
    static constexpr int width = 92;
    struct View {
        int height{};
        std::string_view tip;
        bool jumped{};
    };
    void close() { open_ = false; first_ = 0; }
    View draw(Surface& ui, int right, int top, CodeDocument& doc, const CodeDiagnostics& local,
              std::span<const LspIssue> issues) {
        View view;
        const bool hasLocal = !local.message().empty();
        const int count = int(issues.size()) + int(hasLocal);
        Box button{ui.width - width, ui.height - 48, width - 4, 22};
        if (ui.button(button, "Issues " + std::to_string(count), open_, open_ || count)) {
            if (open_) close();
            else open_ = true;
        }
        if (count && ui.hover(button)) view.tip = hasLocal ? local.message() : issues.front().message;
        if (!open_) return view;

        // Only an explicit toggle or a window resize changes the space reserved for diagnostics.
        const int rows = std::clamp((button.y - top - 60) / 22, 0, 4);
        if (!rows) return view;
        view.height = rows * 22;
        Box list{right, button.y - view.height, ui.width - right, view.height};
        ui.fill(list, Palette::panel);
        ui.fill({list.x, list.y, list.w, 1}, Palette::divider);
        if (!count) ui.text({right + 8, list.y, list.w - 12, 22}, "No issues", Palette::muted);
        first_ = std::clamp(first_ + ui.scroll(list), 0, std::max(0, count - rows));
        for (int i = first_; i < std::min(first_ + rows, count); ++i) {
            const auto* issue = hasLocal && i == 0 ? nullptr : &issues[i - int(hasLocal)];
            const auto& message = issue ? issue->message : local.message();
            const auto pos = issue ? issue->range.start : LspPosition{unsigned(std::max(0, local.row())), local.column()};
            const bool link = (issue || local.row() >= 0) && pos.line < unsigned(doc.lineCount());
            const auto prefix = link ? std::to_string(pos.line + 1) + ":" + std::to_string(pos.character + 1) + "  " : "";
            Box row{right, list.y + 22 * (i - first_), list.w, 22};
            if (ui.hover(row)) {
                view.tip = message;
                ui.fill(row, Palette::hover);
                if (link) ui.cursor(row, CursorShape::Hand);
            }
            ui.text({right + 8, row.y, row.w - 12, 22}, prefix + message,
                    issue && issue->warning ? Palette::warning : Palette::error);
            if (link && ui.click(row)) {
                doc.move(lspOffset(doc.text, pos).value_or(doc.lineStart(int(pos.line))));
                view.jumped = true;
            }
        }
        return view;
    }
};
}
