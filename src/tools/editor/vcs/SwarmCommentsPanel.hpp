#pragma once

#include "RevisionUi.hpp"
#include "SwarmFetch.hpp"

namespace Editor::Vcs {
class SwarmCommentsPanel {
    struct Line { std::string text; unsigned color; };
    std::string review_, error_;
    std::optional<SwarmComments> page_;
    std::vector<Line> lines_;
    int width_{}, first_{};
    std::future<Result<SwarmComments>> request_;
    std::string loading_;
    std::stop_source stop_;

    void wrap(int width) {
        if (width == width_) return;
        width_ = width;
        lines_.clear();
        if (!page_) return;
        auto add = [&](std::string_view value, unsigned color) {
            while (!value.empty()) {
                auto text = TextInput::visibleText({0,0,width,22},value);
                if (!text.empty()) lines_.push_back({std::string(text),color});
                value.remove_prefix(text.size());
                if (!value.empty() && value.front() == '\n') value.remove_prefix(1);
                else if (text.empty()) break;
            }
        };
        for (const auto& item : page_->entries) {
            auto heading = "#" + std::to_string(item.id) + "  " + item.user;
            if (item.version) heading += "   v" + std::to_string(item.version);
            if (!item.task.empty()) heading += "   " + item.task;
            add(heading,Palette::heading);
            auto location = item.file;
            if (item.left) location += "    Old line " + std::to_string(item.left);
            if (item.right) location += "    New line " + std::to_string(item.right);
            add(location,Palette::secondary);
            add(item.body,Palette::text);
            lines_.push_back({{},Palette::text});
        }
    }
    void replace(Result<SwarmComments> next) {
        if (!next) {
            error_ = next.error();
            return;
        }
        page_ = std::move(*next);
        error_.clear();
        first_ = width_ = 0;
    }

public:
    bool open{};
    ~SwarmCommentsPanel() { stop_.request_stop(); }
    void show() {
        open = true;
        if (std::getenv("ALPHA_SWARM_URL")) refresh();
    }
    void refresh() {
        if (request_.valid() || review_.empty()) return;
        error_.clear();
        stop_ = {};
        loading_ = review_;
        request_ = std::async(std::launch::async,SwarmFetch::run,review_,stop_.get_token());
    }
    void inspect(std::string id) {
        if (review_ == id) return;
        stop_.request_stop();
        open=false;
        error_.clear();
        lines_.clear();
        page_.reset();
        width_=first_=0;
        review_ = std::move(id);
    }
    bool available() const { return !review_.empty(); }
    void draw(Surface& ui, Box area, Window* window, const std::filesystem::path& project) {
        if (request_.valid() && request_.wait_for(std::chrono::milliseconds(0))==std::future_status::ready) {
            auto reply=request_.get();
            if (loading_==review_ && !stop_.stop_requested()) replace(std::move(reply));
            else if (std::getenv("ALPHA_SWARM_URL")) refresh();
        }
        const auto [x,y,w,h] = area;
        ui.fill(area, Palette::inset);
        ui.text({x+12,y+10,w-114,26},"Swarm review #" + review_ + "   /   Comments",Palette::heading);
        if (ui.button({x+w-96,y+10,84,26},"Back")) {
            open = false;
            return;
        }
        if (w < 330 || h < 190) {
            ui.text({x+12,y+50,w-24,22},"Enlarge the review pane.",Palette::secondary);
            return;
        }
        if (ui.button({x+12,y+44,100,26},"Paste JSON",false,window && !request_.valid())) {
            auto text = window->clipboardText();
            if (text) replace(SwarmComments::decode(*text,review_));
            else error_ = "Cannot read clipboard";
        }
        if (ui.button({x+118,y+44,90,26},"Load file",false,!request_.valid()))
            replace(SwarmComments::read(project,review_));
        if (ui.button({x+214,y+44,102,26},request_.valid()?"Loading...":"Refresh",false,!request_.valid())) refresh();
        if (page_ && w>460) ui.text({x+322,y+44,w-330,26},std::to_string(page_->entries.size())+" loaded",Palette::heading);
        ui.text({x+12,y+76,w-24,22},"build/reviews/" + review_ + ".json",Palette::secondary);
        if (!error_.empty()) ui.text({x+12,y+99,w-24,22},error_,Palette::error);
        else ui.text({x+12,y+99,w-24,22},"Swarm comments   /   up to 1024 entries",Palette::muted);
        Box content{x+12,y+132,w-24,h-142};
        wrap(content.w-18);
        const int end = revision_ui::scroll(ui,content,first_,int(lines_.size()),22);
        for (int i = first_; i < end; ++i)
            ui.text({content.x,content.y+(i-first_)*22,content.w-18,22},lines_[i].text,lines_[i].color);
    }
};
}
