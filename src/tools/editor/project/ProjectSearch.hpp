#pragma once
#include "ProjectIndex.hpp"
#include "ProjectReplaceJob.hpp"
#include "TextInput.hpp"
#include "ScrollBar.hpp"
#include "../core/Time.hpp"
#include <array>
#include <future>

namespace Editor {
class ProjectFinder {
    using Results = ProjectSearch::Results;
    enum Field { Query, Replacement, Include, Exclude, Fields };
    bool active_{}, content_{}, replacing_{}, pending_{}, openFirst_{}, probing_{};
    SearchOptions modes_[2]{{.matchCase = false}, {}};
    std::array<CodeDocument, Fields> fields_;
    int left_[Fields]{};
    Field focus_{Query};
    ScrollBar vertical_;
    std::string previous_[2], message_;
    int index_{}, first_{};
    std::uint64_t due_{}, nextIndexCheck_{};
    Results results_;
    std::vector<ProjectChange> last_;
    ProjectReplaceJob replacementJob_;
    ProjectSearch::Path root_;
    std::future<Results> job_;
    std::stop_source cancel_;
    struct Session {
        ProjectSearch index;
        ProjectSearch::Drafts drafts;
    };
    std::shared_ptr<Session> session_;
    auto& options() { return modes_[content_]; }
    bool busy() const { return pending_ || job_.valid(); }
    void changed() {
        cancel_.request_stop();
        pending_ = true;
        openFirst_ = false;
        due_ = ticks() + 140;
        results_ = {};
        message_.clear();
        index_ = first_ = 0;
    }
    void update(bool interacting) {
        if (!collectCompleted()) return;
        const auto now = ticks();
        if (pending_ ? now < due_ : interacting || now < nextIndexCheck_ || (content_ && fields_[Query].text.empty()))
            return;
        probing_ = !pending_;
        pending_ = false;
        cancel_ = {};
        std::optional<std::string> replacement;
        if (replacing_) replacement = fields_[Replacement].text;
        job_ = std::async(std::launch::async, [session = session_, root = root_, query = fields_[Query].text,
                                               content = content_, settings = options(),
                                               include = content_ ? fields_[Include].text : std::string{},
                                               exclude = content_ ? fields_[Exclude].text : std::string{},
                                               replacement = std::move(replacement), probe = probing_,
                                               token = cancel_.get_token()] {
            return session->index.scan(root, query, content, session->drafts, token, settings, include, exclude,
                                       replacement ? std::optional<std::string_view>(*replacement) : std::nullopt,
                                       probe);
        });
    }
    void close() {
        previous_[content_] = fields_[Query].text;
        active_ = pending_ = false;
        cancel_.request_stop();
        results_ = {};
        session_.reset();
        fields_[Query] = {};
        collectCompleted();
    }
    void field(Surface& ui, Box box, Field key, std::string_view placeholder) {
        if (TextInput::field(ui, box, fields_[key], left_[key], focus_ == key, placeholder)) focus_ = key;
    }
    void tab(bool back) {
        constexpr Field order[]{Query, Replacement, Include, Exclude};
        for (int i = 1; i <= Fields; ++i) {
            const auto next = order[(focus_ + Fields + (back ? -i : i)) % Fields];
            if (content_ && (replacing_ || next != Replacement)) {
                focus_ = next;
                auto& field = fields_[focus_];
                field.move(0);
                field.move(field.text.size(), true);
                break;
            }
        }
    }
    void startChanges(ProjectChangeDirection direction, std::optional<std::size_t> file, auto&& prepare) {
        const bool undo = direction == ProjectChangeDirection::Undo;
        auto& source = undo ? last_ : results_.changes;
        auto changes = std::span<const ProjectChange>(source);
        if (file) changes = changes.subspan(*file, 1);
        if (auto status = prepare(changes, direction); !status) {
            message_ = status.error();
            return;
        }
        std::vector<ProjectChange> plan;
        if (file) plan.push_back(std::move(source[*file]));
        else plan = std::move(source);
        results_ = {};
        replacementJob_.start(root_, std::move(plan), direction);
    }
    void collectReplacement(auto&& accept, auto&& drafts) {
        auto result = replacementJob_.collect();
        if (!result) return;
        const bool undo = result->direction == ProjectChangeDirection::Undo;
        const auto count = result->changes.size();
        if (result->status) {
            accept(result->changes, result->direction);
            if (!undo) last_ = std::move(result->changes);
            session_->drafts = drafts();
        } else if (undo) {
            last_ = std::move(result->changes);
        }
        changed();
        message_ = result->status ? (undo ? "Restored " : "Updated ") + std::to_string(count) + " files"
                                  : result->status.error();
        due_ = 0;
    }
    void drawProgress(Surface& ui, const auto& events) {
        const auto progress = replacementJob_.progress();
        const bool rollback = progress.phase == ProjectChangePhase::Rollback;
        const auto title = rollback ? "Rolling back" : progress.phase == ProjectChangePhase::Verify
                            ? "Checking files" : progress.direction == ProjectChangeDirection::Undo
                            ? "Restoring files" : "Writing files";
        const int width = std::clamp(ui.width - 24, 1, 440);
        Box box{(ui.width - width) / 2, std::max(8, (ui.height - 100) / 3), width, 100};
        ui.fill(box, Palette::surface);
        ui.outline(box, Palette::divider);
        const auto counter = std::to_string(progress.done) + " / " + std::to_string(progress.total);
        ui.text({box.x + 12, box.y + 7, width - 24, 24}, std::string(title) + "   " + counter);
        Box bar{box.x + 12, box.y + 41, std::max(0, width - 24), 8};
        ui.fill(bar, Palette::field);
        ui.fill({bar.x, bar.y, int(std::size_t(bar.w) * progress.done / std::max(std::size_t{1}, progress.total)),
                 bar.h}, Palette::focus);
        const bool escape = std::ranges::any_of(events, [](const auto& event) {
            return event.key.scancode == Alpha::Engine::Key::Escape;
        });
        const bool stopping = replacementJob_.stopping();
        if ((ui.button({box.x + width - 110, box.y + 62, 98, 25}, stopping ? "Cancelling..." : "Cancel",
                       false, !stopping && !rollback) || escape) && !rollback)
            replacementJob_.cancel();
    }

  public:
    explicit ProjectFinder(ProjectSearch::Path root = project.root) : root_(std::move(root)) {}
    ~ProjectFinder() { cancel_.request_stop(); }
    bool active() const { return active_; }
    bool writing() const { return replacementJob_.active(); }
    bool collectCompleted() {
        if (!job_.valid()) return true;
        if (job_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
        auto result = job_.get();
        if (active_ && !cancel_.stop_requested() && !result.unchanged) results_ = std::move(result);
        probing_ = false;
        nextIndexCheck_ = ticks() + 750;
        return true;
    }
    void open(bool content, ProjectSearch::Drafts drafts, std::string selection, bool replace = false) {
        if (writing()) return;
        if (active_) close();
        active_ = true;
        content_ = content;
        replacing_ = content && replace;
        session_ = std::make_shared<Session>();
        session_->drafts = std::move(drafts);
        fields_[Query] = {};
        focus_ = Query;
        left_[Query] = 0;
        const bool seed = content && !selection.empty() && !selection.contains('\n') && selection.size() <= 256;
        if (seed) options().regex = false;
        fields_[Query].text = seed ? std::move(selection) : previous_[content];
        fields_[Query].move(fields_[Query].text.size(), true);
        changed();
        due_ = 0;
    }

    void draw(Surface& ui, const auto& events, Alpha::Engine::Window* window,
              auto choose, auto prepare, auto acceptChanges, auto drafts) {
        collectReplacement(acceptChanges, drafts);
        if (writing()) return drawProgress(ui, events);
        const int width = std::clamp(ui.width - 24, 1, 820), step = content_ ? 42 : 23;
        const int header = replacing_ ? 132 : content_ ? 100 : 68;
        const int footer = replacing_ ? 62 : 36;
        const int rows = std::clamp((ui.height - header - footer - 24) / step, 1, content_ ? 10 : 16);
        const Box box{(ui.width - width) / 2, std::max(8, (ui.height - rows * step - header - footer) / 3),
                      width, rows * step + header + footer};
        if (ui.mouse.pressed && !ui.hover(box)) return close();
        update(ui.mouse.pressed || !events.empty());
        bool accept = false, replaceAll = false;
        for (const auto& event : events) {
            auto key = event.key.scancode;
            const bool alt = event.key.mod & Alpha::Engine::KeyModifier::Alt;
            if (key == Alpha::Engine::Key::Escape) return close();
            if (key == Alpha::Engine::Key::F5) {
                changed();
                due_ = 0;
                continue;
            }
            if (key == Alpha::Engine::Key::Enter || key == Alpha::Engine::Key::NumpadEnter) {
                replaceAll = replacing_ && (event.key.mod & Alpha::Engine::KeyModifier::Control);
                accept = !replaceAll;
                break;
            }
            if (key == Alpha::Engine::Key::Tab && content_) tab(event.key.mod & Alpha::Engine::KeyModifier::Shift);
            else if (alt && (key == Alpha::Engine::Key::R || key == Alpha::Engine::Key::C || (content_ && key == Alpha::Engine::Key::W))) {
                if (key == Alpha::Engine::Key::R) options().regex = !options().regex;
                else if (key == Alpha::Engine::Key::C) options().matchCase = !options().matchCase;
                else options().wholeWord = !options().wholeWord;
                changed();
            } else if (key == Alpha::Engine::Key::Down) ++index_;
            else if (key == Alpha::Engine::Key::Up) --index_;
            else if (key == Alpha::Engine::Key::PageDown) index_ += rows;
            else if (key == Alpha::Engine::Key::PageUp) index_ -= rows;
            else {
                auto& input = fields_[focus_];
                const auto revision = input.history().head();
                if (!event.text.empty()) TextInput::insert(input, event.text, true);
                else (void)TextInput::edit(input, event.key, window, true);
                if (revision != input.history().head()) changed();
            }
        }
        ui.fill(box, Palette::surface);
        ui.outline(box, Palette::divider);
        ui.text({box.x + 12, box.y + 5, width - 156, 24},
                replacing_ ? "Replace in Files" : content_ ? "Find in Files" : "Find File");
        const int right = box.x + box.w - 10, x = box.x + 10;
        if (ui.button({right - 24, box.y + 5, 24, 22}, "x")) return close();
        if (content_ && ui.button({right - 116, box.y + 5, 86, 22}, replacing_ ? "Find Only" : "Replace...")) {
            replacing_ = !replacing_;
            focus_ = replacing_ ? Replacement : Query;
            changed();
            return;
        }
        const int switches = content_ ? 3 : 2;
        const int controls = right - switches * 28;
        auto& flags = options();
        field(ui, {x, box.y + 34, controls - x - 5, 26}, Query, content_ ? "Search" : "File name or path");
        bool toggled{};
        if (ui.button({controls, box.y + 34, 26, 26}, ".*", flags.regex)) {
            flags.regex = !flags.regex;
            toggled = true;
        }
        if (ui.button({controls + 28, box.y + 34, 26, 26}, "Aa", flags.matchCase)) {
            flags.matchCase = !flags.matchCase;
            toggled = true;
        }
        if (content_ && ui.button({controls + 56, box.y + 34, 26, 26}, "Ab", flags.wholeWord)) {
            flags.wholeWord = !flags.wholeWord;
            toggled = true;
        }
        if (toggled) changed();
        if (replacing_) field(ui, {x, box.y + 66, right - x, 26}, Replacement,
                              flags.regex ? "Replace ($1, $2 or ${name})" : "Replace");
        if (content_) {
            const int filterY = box.y + header - 34;
            const int half = (right - x - 6) / 2;
            field(ui, {x, filterY, half, 26}, Include, "Include files (e.g. src/**/*.cpp)");
            field(ui, {x + half + 6, filterY, right - x - half - 6, 26}, Exclude, "Exclude files");
        }

        const int count = int(results_.hits.size());
        index_ = std::clamp(index_, 0, std::max(0, count - 1));
        first_ = std::clamp(first_, index_ - rows + 1, index_);
        first_ += ui.scroll(box);
        Box list{x, box.y + header, right - x, rows * step};
        vertical_.vertical(ui, list, rows, count, first_);
        if (count > rows) list.w -= ScrollBar::thickness;
        index_ = std::clamp(index_, first_, first_ + rows - 1);
        for (int i = first_; i < std::min(count, first_ + rows); ++i) {
            Box b{list.x, list.y + (i - first_) * step, list.w, step};
            const auto& hit = results_.hits[i];
            if (i == index_ || ui.hover(b)) ui.fill(b, i == index_ ? Palette::accent : Palette::hover);
            ui.text({b.x + 6, b.y, b.w - 12, 22}, hit.label, Palette::heading);
            if (content_) ui.text({b.x + 6, b.y + 21, b.w - 12, 20}, hit.preview, Palette::secondary, false, true);
            if (ui.click(b)) {
                index_ = i;
                accept = !replacing_ || ui.gestures.twice;
            }
        }

        const bool canReplace = !busy() && results_.error.empty() && !results_.changes.empty();
        if (!message_.empty()) ui.text({x, box.y + box.h - footer + 2, right - x, 24}, message_);
        else {
            auto status = !results_.error.empty() ? results_.error
                : busy() && !probing_ ? "Searching..."
                : replacing_ ? std::to_string(results_.replacements) + " changes in " + std::to_string(count) + " files"
                             : std::to_string(count) + (results_.capped ? "+" : "") + " results";
            if (results_.skipped) status += "   Skipped " + std::to_string(results_.skipped) + " large or unreadable files";
            ui.text({x, box.y + box.h - footer + 2, right - x, 24}, status,
                    results_.error.empty() ? Palette::text : Palette::error);
        }
        if (replacing_) {
            auto y = box.y + box.h - 31;
            if (ui.button({x, y, 122, 24}, "Undo Replace", false, !busy() && !last_.empty())) {
                startChanges(ProjectChangeDirection::Undo, {}, prepare);
                return;
            }
            if (canReplace && index_ < int(results_.changes.size()) &&
                ui.button({right - 208, y, 102, 24}, "Replace File")) {
                startChanges(ProjectChangeDirection::Replace, std::size_t(index_), prepare);
                return;
            }
            if (ui.button({right - 100, y, 100, 24}, "Replace All", false, canReplace) || (replaceAll && canReplace)) {
                startChanges(ProjectChangeDirection::Replace, {}, prepare);
                return;
            }
        }
        if (accept && busy()) {
            openFirst_ = true;
            due_ = 0;
        }
        if ((accept || openFirst_) && count && !busy()) {
            auto hit = std::move(results_.hits[index_]);
            auto query = content_ ? fields_[Query].text : std::string{};
            const auto selectedOptions = options();
            close();
            choose(hit, query, selectedOptions);
        }
    }
};
}
