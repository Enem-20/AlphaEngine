#pragma once

#include "RevisionJob.hpp"
#include "RevisionUi.hpp"
#include <ranges>

namespace Editor::Vcs {

// A project comparison is read-only. In particular its file selection must
// never become the selection used for Git staging or Perforce delivery.
class ProjectReview {
    using Kind = Request::Kind;
    Provider provider_{};
    std::vector<Revision> revisions_;
    std::vector<Change> changes_;
    std::vector<std::size_t> visible_;
    std::unique_ptr<DiffView> diff_;
    std::string a_, b_, filter_;
    std::optional<std::size_t> selected_;
    int top_{}, first_{};
    bool more_{}, typing_{};

    void filter() {
        visible_.clear();
        for (std::size_t i = 0; i < changes_.size(); ++i) {
            const auto& change = changes_[i];
            if (filter_.empty() || change.path.contains(filter_) || change.from.contains(filter_))
                visible_.push_back(i);
        }
        first_ = 0;
    }

  public:
    bool typing() const { return typing_; }
    void blur() { typing_ = false; }
    bool paired() const { return !a_.empty() && !b_.empty() && a_ != b_; }

    Request history(Provider provider) {
        *this = ProjectReview{};
        provider_ = provider;
        return {.kind = Kind::ProjectHistory, .provider = provider};
    }
    Request nextPage() const {
        Request request{.kind = Kind::ProjectHistory, .provider = provider_};
        request.offset = revisions_.size();
        if (request.offset) request.a = provider_ == Provider::Perforce ? revisions_.back().id : revisions_.front().id;
        return request;
    }
    Request openFile(std::size_t index) {
        selected_ = index;
        diff_.reset();
        const auto& c = changes_[index];
        return {.kind = Kind::ProjectCompare,
                .provider = provider_,
                .path = c.path,
                .from = c.from,
                .a = a_,
                .b = b_,
                .selected = {c}};
    }
    std::optional<Request> range(std::string a, std::string b) {
        a_ = std::move(a);
        b_ = std::move(b);
        selected_.reset();
        changes_.clear();
        visible_.clear();
        first_ = 0;
        diff_.reset();
        if (!paired()) return {};
        return Request{.kind = Kind::ProjectChanges, .provider = provider_, .a = a_, .b = b_};
    }
    std::optional<Request> receive(Kind kind, Response& done) {
        if (kind == Kind::ProjectHistory) {
            const bool initial = revisions_.empty();
            more_ = done.hasMore && !done.history.empty();
            revisions_.append_range(std::views::as_rvalue(done.history));
            if (initial && !revisions_.empty())
                return range(revisions_.size() > 1 ? revisions_[1].id : "", revisions_.front().id);
        } else if (kind == Kind::ProjectChanges) {
            changes_ = std::move(done.changes);
            filter();
            if (!visible_.empty()) return openFile(visible_.front());
        } else if (kind == Kind::ProjectCompare) {
            diff_ = std::move(done.comparison);
        }
        return {};
    }

  private:
    void log(Surface& ui, Box area, bool busy, auto send) {
        using namespace revision_ui;
        auto [x, y, w, h] = area;
        ui.fill(area, Palette::panel);
        ui.text({x + 10, y + 3, w - 104, 26}, provider_ == Provider::Git ? "Commits" : "Submitted changes",
                Palette::heading);
        if (more_ && ui.button({x + w - 90, y + 3, 82, 25}, "More", false, !busy)) {
            send(nextPage());
            return;
        }
        Box records{x + 4, y + 34, w - 8, h - 37};
        int stop = scroll(ui, records, top_, int(revisions_.size()), 48);
        if (!stop && !busy) ui.text({x + 10, y + 38, w - 20, 25}, "No revisions available", Palette::muted);
        for (int i = top_; i < stop; ++i) {
            const auto& rev = revisions_[i];
            int row = records.y + (i - top_) * 48;
            if (ui.button({x + 6, row, 28, 24}, "A", rev.id == a_, !busy)) send(range(rev.id, b_));
            if (ui.button({x + 37, row, 28, 24}, "B", rev.id == b_, !busy)) send(range(a_, rev.id));
            Box item{x + 69, row, w - 85, 45};
            if (ui.hover(item)) ui.fill(item, Palette::hover);
            if (!busy && ui.click(item) && std::size_t(i + 1) < revisions_.size())
                send(range(revisions_[i + 1].id, rev.id));
            ui.text({x + 71, row, w - 88, 23}, shortId(rev.id) + "  " + rev.date + "  " + rev.author, Palette::heading);
            ui.text({x + 9, row + 23, w - 26, 22}, rev.message, Palette::muted);
        }
    }
    void files(Surface& ui, Box area, const std::vector<TextInput::Input>& events, bool busy, auto send) {
        using namespace revision_ui;
        auto [x, y, w, h] = area;
        ui.fill(area, Palette::panel);
        Box input{x + 6, y + 5, w - 78, 26};
        if (ui.mouse.pressed) typing_ = ui.hover(input);
        if (typing_ && !events.empty()) {
            auto old = filter_;
            typeString(filter_, events);
            if (old != filter_) filter();
        }
        ui.fill(input, Palette::inset);
        if (typing_) ui.outline(input, Palette::accent);
        ui.text({x + 11, y + 5, w - 87, 26}, filter_.empty() ? "Filter changed files..." : filter_,
                filter_.empty() ? Palette::muted : Palette::text);
        if (ui.button({x + w - 67, y + 5, 61, 26}, "Clear", false, !filter_.empty())) {
            filter_.clear();
            filter();
        }
        int end = scroll(ui, {x + 4, y + 36, w - 8, h - 40}, first_, int(visible_.size()), 25);
        if (!end && !busy)
            ui.text({x + 10, y + 38, w - 18, 24},
                    !paired()          ? "Choose two different revisions"
                    : changes_.empty() ? "No changes"
                                       : "No matching files",
                    Palette::muted);
        for (int i = first_; i < end; ++i) {
            const auto index = visible_[i];
            const auto& c = changes_[index];
            Box line{x + 5, y + 36 + (i - first_) * 25, w - 19, 24};
            if (selected_ == index || ui.hover(line))
                ui.fill(line, selected_ == index ? Palette::selection : Palette::hover);
            if (!busy && ui.click(line)) send(openFile(index));
            ui.text({x + 10, line.y, 24, 24}, c.status, statusColor(c.status));
            ui.text({x + 35, line.y, w - 53, 24}, tail(c.path, w - 53));
        }
    }

  public:
    void draw(Surface& ui, GameFrame& frame, Box pane, Box view, const std::vector<TextInput::Input>& events, bool busy,
              auto submit) {
        using namespace revision_ui;
        auto send = [&](std::optional<Request> request) {
            if (request) submit(std::move(*request));
        };
        const int mid = pane.h / 2;
        log(ui, {pane.x, pane.y, pane.w, mid}, busy, send);
        files(ui, {pane.x, pane.y + mid + 2, pane.w, pane.h - mid - 2}, events, busy, send);
        auto [x, y, w, h] = view;
        ui.fill({x, y, w, 94}, Palette::panel);
        sides(ui, {x + 10, y + 5, w - 104, 25}, shortId(a_), shortId(b_), std::to_string(changes_.size()) + " files");
        if (ui.button({x + w - 81, y + 4, 72, 26}, "Swap", false, paired() && !busy)) send(range(b_, a_));
        if (selected_) {
            const auto& c = changes_[*selected_];
            const auto name = c.from.empty() ? c.path : c.from + "  ->  " + c.path;
            ui.text({x + 10, y + 33, w - 18, 26}, tail(name, w - 20));
            ui.text({x + 10, y + 61, w - 18, 25}, diff_ ? diff_->sizes() : "", Palette::muted);
        }
        Box body{x, y + 94, w, h - 94};
        if (diff_)
            diff_->draw(ui, frame, body);
        else {
            ui.fill(body, Palette::inset);
            ui.text({body.x + 16, body.y + 12, body.w - 24, 26},
                    busy        ? "Loading..."
                    : !paired() ? "Set A and B in project history"
                    : selected_ ? "Comparison unavailable"
                                : "Choose a changed file",
                    Palette::muted);
        }
    }
};
} // namespace Editor::Vcs
