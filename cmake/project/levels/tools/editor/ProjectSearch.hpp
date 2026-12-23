#pragma once
#include "ProjectIndex.hpp"
#include "TextInput.hpp"
#include "ScrollBar.hpp"
#include <future>

namespace Editor {
class ProjectFinder {
    using Results = ProjectSearch::Results;
    bool active_{}, content_{}, pending_{}, openFirst_{};
    CodeDocument field_;
    ScrollBar vertical_;
    std::string previous_[2];
    int left_{}, index_{}, first_{};
    Uint64 due_{};
    Results results_;
    ProjectSearch::Path root_;
    std::future<Results> job_;
    std::stop_source cancel_;
    struct Session {
        ProjectSearch index;
        ProjectSearch::Drafts drafts;
    };
    std::shared_ptr<Session> session_;
    void changed() {
        cancel_.request_stop();
        pending_ = true;
        openFirst_ = false;
        due_ = SDL_GetTicks() + 140;
        results_ = {};
        index_ = first_ = 0;
    }
    void update() {
        if (!collectCompleted()) return;
        if (!pending_ || SDL_GetTicks() < due_) return;
        pending_ = false;
        cancel_ = {};
        job_ = std::async(std::launch::async, [session = session_, root = root_, query = field_.text,
                                               content = content_, token = cancel_.get_token()] {
            return session->index.scan(root, query, content, session->drafts, token);
        });
    }
    void close() {
        previous_[content_] = field_.text;
        active_ = pending_ = false;
        cancel_.request_stop();
        results_ = {};
        session_.reset();
        field_ = {};
        collectCompleted();
    }

  public:
    explicit ProjectFinder(ProjectSearch::Path root = project.root) : root_(std::move(root)) {}
    ~ProjectFinder() { cancel_.request_stop(); }
    bool active() const { return active_; }
    bool collectCompleted() {
        if (!job_.valid()) return true;
        if (job_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
        auto result = job_.get();
        if (active_ && !cancel_.stop_requested()) results_ = std::move(result);
        return true;
    }
    void open(bool content, ProjectSearch::Drafts drafts, std::string selection) {
        if (active_) close();
        active_ = true;
        content_ = content;
        session_ = std::make_shared<Session>();
        session_->drafts = std::move(drafts);
        field_ = {};
        left_ = 0;
        field_.text = content && !selection.empty() && !selection.contains('\n') && selection.size() <= 256
                          ? selection
                          : previous_[content];
        field_.move(field_.text.size(), true);
        changed();
        due_ = 0;
    }
    void draw(Surface& ui, const auto& events, auto choose) {
        int width = std::min(780, ui.width - 24), step = content_ ? 42 : 23;
        int rows = std::clamp((ui.height - 140) / step, 1, content_ ? 10 : 16);
        Box box{(ui.width - width) / 2, std::max(8, (ui.height - rows * step - 104) / 3), width,
                rows * step + 104};
        bool accept = false;
        if (ui.mouse.pressed && !ui.hover(box)) return close();
        update();
        for (const auto& event : events) {
            auto key = event.key.scancode;
            if (key == SDL_SCANCODE_ESCAPE) return close();
            if (key == SDL_SCANCODE_RETURN || key == SDL_SCANCODE_KP_ENTER) {
                accept = true;
                break;
            }
            if (key == SDL_SCANCODE_DOWN) ++index_;
            else if (key == SDL_SCANCODE_UP) --index_;
            else if (key == SDL_SCANCODE_PAGEDOWN) index_ += rows;
            else if (key == SDL_SCANCODE_PAGEUP) index_ -= rows;
            else {
                auto revision = field_.history().head();
                if (!event.text.empty()) TextInput::insert(field_, event.text, true);
                else TextInput::edit(field_, event.key, true);
                if (revision != field_.history().head()) changed();
            }
        }
        ui.fill(box, 0x292b2f);
        ui.outline(box, 0x66696b);
        ui.text({box.x + 12, box.y + 5, width - 50, 24},
                content_ ? "Find in Files    Ctrl+Shift+F" : "Find File    Ctrl+O");
        if (ui.button({box.x + width - 32, box.y + 5, 24, 22}, "x")) return close();
        TextInput::field(ui, {box.x + 10, box.y + 34, width - 20, 26}, field_, left_, true,
                         content_ ? "Text (case sensitive)" : "File name or path");
        int count = int(results_.hits.size());
        index_ = std::clamp(index_, 0, std::max(0, count - 1));
        first_ = std::clamp(first_, index_ - rows + 1, index_);
        first_ += ui.scroll(box);
        Box list{box.x + 10, box.y + 68, width - 20, rows * step};
        vertical_.vertical(ui, list, rows, count, first_);
        if (count > rows) list.w -= ScrollBar::thickness;
        index_ = std::clamp(index_, first_, first_ + rows - 1);
        for (int i = first_; i < std::min(count, first_ + rows); ++i) {
            Box b{list.x, list.y + (i - first_) * step, list.w, step};
            const auto& hit = results_.hits[i];
            if (i == index_ || ui.hover(b)) ui.fill(b, i == index_ ? 0x325c87 : 0x404448);
            ui.text({b.x + 6, b.y, b.w - 12, 22}, hit.label, 0xd5e6fa);
            if (content_) ui.text({b.x + 6, b.y + 21, b.w - 12, 20}, hit.preview, 0xc4c4c4, false, true);
            if (ui.click(b)) {
                index_ = i;
                accept = true;
            }
        }
        std::string status = pending_ || job_.valid()
                                 ? "Searching..."
                                 : std::to_string(count) + (results_.capped ? "+" : "") + " results";
        if (results_.skipped) status += "    Skipped " + std::to_string(results_.skipped) + " large files";
        ui.text({box.x + 12, box.y + box.h - 30, width - 24, 24}, status + "    Enter Open    Esc Close");
        if (accept && (pending_ || job_.valid())) {
            openFirst_ = true;
            due_ = 0;
        }
        if ((accept || openFirst_) && count) {
            auto hit = std::move(results_.hits[index_]);
            auto query = content_ ? field_.text : std::string{};
            close();
            choose(hit, query);
        }
    }
};
}
