#pragma once
#include "PerforceDirectory.hpp"
#include "DropdownList.hpp"
#include "TextInput.hpp"

namespace Editor::Vcs {
class PerforcePicker {
    PerforceDirectory directory_;
    DropdownList list_;
    std::optional<DirectoryKind> kind_;
    DirectoryPage page_;
    std::string status_;
    bool failed_{};
    Box bounds_{};
    static constexpr int row = 22;
    void loading() {
        page_ = {};
        list_.open(0);
        failed_ = false;
        status_ = owns(DirectoryKind::Depots) ? "Loading depots...   You can keep typing."
                                              : "Looking up names...   You can keep typing.";
    }
    void retry() {
        directory_.retry();
        loading();
    }
    void choose(CodeDocument& field, int index) {
        if (index < 0 || index >= int(page_.options.size())) return close();
        const auto& option = page_.options[index];
        if (option.stream) return;
        const auto value = owns(DirectoryKind::Depots) ? DepotView(field.text).complete(option.name) : option.name;
        field.move(0);
        field.move(field.text.size(), true);
        field.replace(value);
        close();
    }
  public:
    bool active() const { return kind_.has_value(); }
    bool owns(DirectoryKind kind) const { return kind_ == kind; }
    bool captures(const Surface& ui) const { return active() && (ui.hover(bounds_) || list_.dragging()); }
    void close() {
        directory_.cancel();
        kind_.reset();
        bounds_ = {};
        page_ = {};
    }
    void show(DirectoryQuery query, bool typing) {
        kind_ = query.kind;
        loading();
        directory_.request(std::move(query), typing);
    }
    bool key(Key key, CodeDocument& field) {
        if (!active()) return false;
        switch (key) {
        case Key::Up: case Key::Down: case Key::PageUp: case Key::PageDown:
            list_.navigate(key, (bounds_.h - 2) / row - 1, int(page_.options.size()));
            return true;
        case Key::Enter: case Key::NumpadEnter:
            if (failed_) retry();
            else if (!page_.options.empty()) choose(field, list_.highlighted());
            return true;
        default: return false;
        }
    }
    void draw(Surface& ui, const std::filesystem::path& root, Box anchor, CodeDocument& field) {
        if (!active()) return;
        if (auto response = directory_.poll(root)) {
            failed_ = !*response;
            if (failed_) status_ = response->error();
            else {
                page_ = std::move(**response);
                std::string_view current = field.text;
                if (owns(DirectoryKind::Depots)) current = DepotView(current).name;
                auto at = std::ranges::find(page_.options, current, &DirectoryPage::Option::name);
                list_.open(at == page_.options.end() || at->stream ? 0 : int(at - page_.options.begin()));
                if (page_.more) status_ = "First 200 results. Type a longer prefix to narrow the list.";
                else if (!page_.options.empty() && page_.options.front().stream)
                    status_ = "Choose an existing stream workspace in the Workspace field above.";
                else if (!page_.options.empty()) status_ = "Up / Down    Enter to select    Esc to dismiss";
                else if (owns(DirectoryKind::Depots))
                    status_ = "No name matches the filter. Depots loaded: " + std::to_string(page_.total);
                else status_ = "No matches. You can enter a name manually.";
            }
        }
        const int count = int(page_.options.size());
        const int rows = std::min({6, count, std::max(1, (ui.height - anchor.y - anchor.h - 2) / row - 1)});
        bounds_ = {anchor.x, anchor.y + anchor.h, anchor.w, (rows + 1) * row + 2};
        if (bounds_.y + bounds_.h > ui.height) bounds_.y = anchor.y - bounds_.h;
        auto [x, y, width, height] = bounds_;
        ui.fill(bounds_, Palette::surface);
        ui.outline(bounds_, Palette::divider);
        const int footer = y + 1 + rows * row;
        int right = x + width - 2;
        if (failed_ || (owns(DirectoryKind::Depots) && page_.total)) {
            right -= 76;
            if (ui.button({right, footer, 76, row}, failed_ ? "Retry" : "Refresh")) {
                retry();
                return;
            }
            if (!failed_ && !rows) {
                right -= 82;
                if (ui.button({right, footer, 80, row}, "Show all")) {
                    directory_.showAllDepots();
                    return;
                }
            }
        }
        ui.text({x + 6, footer, right - x - 12, row}, status_, failed_ ? Palette::error : Palette::muted);
        if (!rows) return;
        auto content = list_.draw(ui, {x + 1, y + 1, width - 2, rows * row}, rows, count);
        for (int i = list_.first(); i < list_.first() + rows; ++i) {
            Box item{content.x, content.y + (i - list_.first()) * row, content.w, row};
            if (i == list_.highlighted()) ui.fill(item, Palette::accent);
            const auto& option = page_.options[i];
            const int labelWidth = owns(DirectoryKind::Depots) ? 266 : 0;
            ui.text({item.x + 7, item.y, item.w - 14 - labelWidth, row}, option.name,
                    option.stream ? Palette::muted : Palette::text);
            if (labelWidth)
                ui.text({item.x + item.w - labelWidth, item.y, labelWidth, row},
                        option.stream ? "Stream - use existing workspace" : "Local", Palette::muted);
            if (ui.click(item)) {
                choose(field, i);
                return;
            }
        }
    }
};
} // namespace Editor::Vcs
