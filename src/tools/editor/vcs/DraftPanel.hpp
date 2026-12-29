#pragma once

#include "AccessHint.hpp"
#include "DraftCheckout.hpp"
#include "RevisionUi.hpp"
#include <utility>

namespace Editor::Vcs {
class DraftPanel {
    using Path = std::filesystem::path;
    std::vector<Path> paths_;
    std::uint64_t revision_{};
    int first_{}, selected_{};
    bool reveal_{}, reload_{true}, conflict_{}, copied_{};
    std::string error_, copyError_;
    std::unique_ptr<DiffView> diff_;
    RevisionJob job_;

    static std::string utf8(const Path& path) {
        auto text = path.generic_u8string();
        return {text.begin(), text.end()};
    }
    void invalidate() {
        job_.cancel();
        reload_ = true;
        diff_.reset();
        error_.clear();
        copyError_.clear();
        copied_ = false;
    }
    void compare(const Path& root, const std::string& path) {
        // Do not wait for a displaced comparison on the UI thread. Drain its
        // result before starting the latest selection, even on A -> B -> A.
        if (auto done = job_.take(); done && !reload_ && revision_ == OfflineEdits::draftRevision()) {
            diff_ = std::move(done->comparison);
            error_ = std::move(done->error);
            if (!diff_ && error_.empty()) error_ = "Comparison unavailable";
        }
        if (!reload_ || job_.running()) return;
        reload_ = false;
        job_.submit(root, {.kind = Request::Kind::Compare, .provider = Provider::Perforce, .path = path,
                           .a = "work", .b = "draft", .offline = true});
    }
    bool files(Surface& ui, Box pane, Window* window, const Path& root) {
        constexpr int height = 45;
        const int rows = int(paths_.size());
        ui.fill(pane, Palette::panel);
        ui.text({pane.x + 10, pane.y + 3, pane.w - 152, 27}, "Local drafts   " + std::to_string(rows), Palette::heading);
        if (!rows) return false;
        Box list{pane.x + 4, pane.y + 34, pane.w - 8, pane.h - 38};
        auto select = [&](int i) {
            if (i == selected_ || i < 0 || i >= rows) return;
            selected_ = i;
            reveal_ = true;
            invalidate();
        };
        if (window && window->isKeyPressed(Key::Up)) select(selected_ - 1);
        if (window && window->isKeyPressed(Key::Down)) select(selected_ + 1);
        if (std::exchange(reveal_, false))
            first_ = std::clamp(first_, selected_ - std::max(1, list.h / height) + 1, selected_);
        const int end = revision_ui::scroll(ui, list, first_, rows, height);
        // Offscreen rows are checked when requesting the review, not every frame.
        bool available = first_ != 0 || end != rows;
        for (int i = first_; i < end; ++i) {
            Box row{list.x, list.y + (i - first_) * height, list.w - 11, height - 1};
            ui.cursor(row, CursorShape::Hand);
            if (ui.click(row)) select(i);
            if (i == selected_ || ui.hover(row)) ui.fill(row, i == selected_ ? Palette::selection : Palette::hover);
            const auto access = OfflineEdits::access(root / paths_[i]);
            const auto blocked = DraftCheckout::blocked(access);
            available |= blocked.empty();
            const int label = access.syncing ? 123 : 92;
            const int width = row.w - 12 - (blocked.empty() ? 0 : label);
            ui.text({row.x + 6, row.y, width, 23}, revision_ui::tail(utf8(paths_[i].filename()), width));
            if (!blocked.empty())
                ui.text({row.x + row.w - label, row.y, label - 2, 23}, blocked,
                        access.syncing ? Palette::heading : Palette::warning, true);
            auto parent = utf8(paths_[i].parent_path());
            ui.text({row.x + 6, row.y + 22, row.w - 12, 21},
                    parent.empty() ? "Project root" : revision_ui::tail(parent, row.w - 12), Palette::muted);
        }
        return available;
    }

  public:
    bool open{};
    std::size_t count() {
        const auto revision = OfflineEdits::draftRevision();
        if (revision_ != revision) {
            auto next = OfflineEdits::draftPaths();
            if (!paths_.empty()) {
                auto it = std::ranges::find(next, paths_[selected_]);
                if (it != next.end()) selected_ = int(it - next.begin());
                else selected_ = std::min(selected_, std::max(0, int(next.size()) - 1));
            }
            paths_ = std::move(next);
            revision_ = revision;
            reveal_ = true;
            invalidate();
        }
        if (!open && !reload_) invalidate();
        if (reload_) (void)job_.take();
        return paths_.size();
    }
    void focus(const Path& relative) {
        open = true;
        if (relative.empty() || !count()) return;
        if (auto it = std::ranges::find(paths_, relative); it != paths_.end()) {
            selected_ = int(it - paths_.begin());
            reveal_ = true;
            invalidate();
        }
    }
    void draw(Surface& ui, GameFrame& frame, Box pane, Box view, Window* window, const Path& root,
              bool busy, auto&& checkout) {
        count();
        auto [x, y, w, h] = view;
        ui.fill(view, Palette::inset);
        if (!paths_.empty() && !OfflineEdits::bound(root)) {
            invalidate();
            ui.fill(pane, Palette::panel);
            ui.text({x + 12, y + 12, w - 24, 26}, "Perforce workspace changed. Reopen Version Control.", Palette::warning);
            return;
        }
        const bool available = files(ui, pane, window, root);
        if (paths_.empty()) {
            ui.text({x + 12, y + 12, w - 24, 26}, "No saved local drafts", Palette::heading);
            ui.text({x + 12, y + 40, w - 24, 26}, "Checkout runs automatically on save and when Perforce reconnects.",
                    Palette::muted);
            return;
        }
        if (ui.button({pane.x + pane.w - 137, pane.y + 4, 130, 26}, "Check out all...", false, !busy && available) &&
            revision_ == OfflineEdits::draftRevision()) checkout(std::span<const Path>(paths_));
        const auto& relative = paths_[selected_];
        const auto file = root / relative;
        const auto access = OfflineEdits::access(file);
        if (access.state != SaveState::Draft || revision_ != OfflineEdits::draftRevision()) {
            invalidate();
            return;
        }
        const bool conflict = access.reason == AccessReason::Pending;
        if (conflict_ != conflict) {
            conflict_ = conflict;
            invalidate();
        }
        const auto path = utf8(relative);
        ui.fill({x, y, w, 130}, Palette::panel);
        ui.text({x + 10, y + 4, w - 132, 26}, revision_ui::tail(path, w - 132), Palette::heading);
        if (ui.button({x + w - 112, y + 4, 102, 26}, "Reload diff")) invalidate();
        compare(root, path);
        const Box status{x + 10, y + 33, w - 20, 24};
        AccessHint::icon(ui, {status.x, status.y, 16, status.h}, access);
        ui.text({status.x + 22, status.y, 118, status.h}, AccessHint::title(access),
                access.syncing ? Palette::heading : conflict ? Palette::error : Palette::warning);
        ui.text({status.x + 142, status.y, status.w - 142, status.h}, access.message,
                conflict ? Palette::warning : Palette::text);
        if (ui.button({x + 10, y + 61, 113, 26}, "Check out...", false,
                      !busy && DraftCheckout::blocked(access).empty()) &&
            revision_ == OfflineEdits::draftRevision()) checkout(std::span<const Path>(&relative, 1));
        if (ui.button({x + 129, y + 61, 101, 26}, copied_ ? "Copied" : "Copy path", false, window != nullptr)) {
            const auto location = OfflineEdits::draftLocation(file);
            if (location.empty()) copyError_ = "Draft unavailable";
            else if (auto s = window->setClipboardText(utf8(location)); !s) copyError_ = s.error();
            else copyError_.clear();
            copied_ = copyError_.empty();
        }
        ui.text({x + 241, y + 61, w - 251, 26},
                copyError_.empty() ? AccessHint::saveHint(access) : std::string_view(copyError_),
                copyError_.empty() ? Palette::muted : Palette::error);
        revision_ui::sides(ui, {x + 10, y + 94, w - 20, 28}, "Working copy", "Local draft",
                           diff_ ? std::string_view(diff_->sizes()) : std::string_view{});
        if (diff_) diff_->draw(ui, frame, {x, y + 130, w, h - 130});
        else ui.text({x + 12, y + 138, w - 24, 26}, error_.empty() ? "Comparing local files..." : error_,
                     error_.empty() ? Palette::muted : Palette::error);
        if (ui.hover(status)) AccessHint::tooltip(ui, access);
    }
};
} // namespace Editor::Vcs
