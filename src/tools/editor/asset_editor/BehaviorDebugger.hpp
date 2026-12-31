#pragma once
#include "BehaviorProgram.hpp"
#include "Surface.hpp"
#include <algorithm>
#include <cstdio>
#include <memory>
#include <optional>

namespace Editor::Behavior {
class Debugger {
    using Trace = Alpha::Engine::BehaviorTrace;
    using Break = Trace::Break;
  public:
    using Attach = Trace::Inspector (*)(std::uint64_t, const Graph&);
  private:
    std::shared_ptr<Trace::Recorder> trace_;
    Attach attach_{};
    std::optional<std::uint64_t> signature_;
    unsigned offset_{};
    int filter_{-1}, cursor_{-1}, focus_{-1};
    Break condition_{};
    bool visible_{}, live_{};

    void visit(const Trace::Sample& frame, int index) {
        if (index < 0 || unsigned(index) >= frame.count) return;
        cursor_ = index;
        focus_ = int(frame.steps[index].node);
    }

  public:
    void trace(std::shared_ptr<Trace::Recorder> t, Attach attach = nullptr) {
        trace_ = std::move(t);
        attach_ = attach;
    }
    void identify(const std::filesystem::path& path, const Graph& graph) {
        signature_.reset();
        offset_ = 0;
        cursor_ = focus_ = filter_ = -1;
        condition_ = Break::Never;
        visible_ = live_ = false;
        if (!trace_) return;
        auto id = Program::signature(graph, path.stem().stem().string());
        if (!id) return;
        std::uint64_t key{};
        if (auto result = std::from_chars(id->data(), id->data() + id->size(), key, 16); result.ec != std::errc{})
            return;
        signature_ = key;
        visible_ = trace_->size(key) || trace_->recording(key);
        if (visible_) {
            filter_ = trace_->filter();
            condition_ = trace_->condition();
            live_ = trace_->live();
            if (auto* frame = sample(false); frame && frame->breakNode >= 0)
                focus_ = frame->breakNode;
        }
    }
    int takeFocus() {
        const int result = focus_;
        focus_ = -1;
        return result;
    }
    bool visible() const { return visible_; }
    void toggle() { visible_ = !visible_; }
    const Trace::Sample* sample(bool dirty) const {
        if (!visible_ || dirty || !signature_) return nullptr;
        return trace_->recent(*signature_, offset_);
    }
    void draw(Surface& ui, Box area, bool dirty, int selected, const Graph* graph = nullptr) {
        const int x = area.x + 8, y = area.y + 5, w = area.w - 16;
        ui.fill(area, Palette::panel);
        auto note = [&](int row, const std::string& text) {
            if (row + 26 <= area.h) ui.text({x, y + row, w, 21}, text, Palette::secondary);
        };
        if (!trace_ || !signature_ || dirty) {
            note(0, "Save and build the module.");
            note(24, "Then reopen this graph.");
            return;
        }
        const auto key = *signature_;
        const bool armed = trace_->recording(key);
        if (ui.button({x, y, 27, 23}, "-", false, !armed && filter_ >= 0))
            filter_ = std::max(-1, filter_ - (ui.gestures.shift ? 10 : 1));
        std::string filter = filter_ < 0 ? "All actors" : "Actor index " + std::to_string(filter_);
        ui.text({x + 36, y, w - 70, 23}, filter);
        if (ui.button({x + w - 27, y, 27, 23}, "+", false, !armed && filter_ < 1000000))
            filter_ = std::min(1000000, filter_ + (ui.gestures.shift ? 10 : 1));
        constexpr const char* modes[]{"Record", "Break on hit", "Break if != 0", "Break if = 0"};
        const int target = armed ? int(trace_->node()) : selected;
        std::string mode = modes[int(condition_)];
        if (condition_ != Break::Never)
            mode += target < 0 ? " / select node" : " / node " + std::to_string(target + 1);
        if (ui.button({x, y + 27, w, 23}, mode, condition_ != Break::Never, !armed))
            condition_ = Break((int(condition_) + 1) % 4);
        const bool interactive = attach_ && graph && condition_ != Break::Never;
        if (interactive && ui.button({x + w - 72, y + 54, 72, 23}, live_ ? "Live" : "Frame", live_, !armed))
            live_ = !live_;
        if (ui.button({x, y + 54, interactive ? w - 76 : w, 23}, armed ? "Stop recording" : "Arm next Play", armed,
                      armed || condition_ == Break::Never || selected >= 0)) {
            if (armed) trace_->stop();
            else {
                auto inspector = interactive && live_ ? attach_(key, *graph) : nullptr;
                trace_->arm(key, filter_, condition_, selected < 0 ? 0 : unsigned(selected), inspector);
                offset_ = 0;
                cursor_ = -1;
            }
        }
        const auto count = trace_->size(key);
        if (!count) {
            note(87, armed ? "Close, Play, then Stop." : "Build Module before arming.");
            note(109, armed ? "Reopen graph for results." : "Choose a mode above.");
            note(131, condition_ == Break::Never ? "Keeps 16 actor updates." :
                      live_ ? "Stops inside the graph." : "Pauses after the hit frame.");
            if (interactive) note(153, live_ ? "F10 step / F5 continue" : "Click Frame for live steps.");
            return;
        }
        if (ui.button({x, y + 81, 58, 23}, "Older", false, offset_ + 1 < count)) { ++offset_; cursor_ = -1; }
        if (ui.button({x + w - 58, y + 81, 58, 23}, "Newer", false, offset_ > 0)) { --offset_; cursor_ = -1; }
        const auto* frame = sample(false);
        if (!frame) return;
        ui.text({x + 64, y + 81, w - 128, 23}, "Actor " + std::to_string(frame->index), Palette::heading);
        if (ui.button({x, y + 108, 73, 23}, "Prev", false, cursor_ > 0)) visit(*frame, cursor_ - 1);
        if (ui.button({x + 77, y + 108, 73, 23}, "Next", false, cursor_ + 1 < int(frame->count)))
            visit(*frame, cursor_ + 1);
        if (ui.button({x + 154, y + 108, w - 154, 23}, "Slowest", false, frame->count > 0)) {
            auto* it = std::max_element(frame->steps, frame->steps + frame->count,
                                        [](auto a, auto b) { return a.nanoseconds < b.nanoseconds; });
            visit(*frame, int(it - frame->steps));
        }
        char text[80];
        if (cursor_ >= 0 && unsigned(cursor_) < frame->count &&
            (focus_ >= 0 || selected == int(frame->steps[cursor_].node))) {
            const auto& step = frame->steps[cursor_];
            std::snprintf(text, sizeof text, "Step %d/%u  %.3f us", cursor_ + 1, frame->count, step.nanoseconds / 1000.);
            note(135, text);
            std::snprintf(text, sizeof text, "Node %u = %.9g%s", step.node + 1, step.value,
                          frame->replaced(cursor_) ? " (edited)" : "");
            note(157, text);
        } else {
            if (selected < 0) note(135, "Select a node to inspect.");
            else if (!frame->hit(selected)) note(135, "Node did not run.");
            else {
                std::snprintf(text, sizeof text, "Node %d = %.9g", selected + 1, frame->values[selected]);
                note(135, text);
            }
            note(157, "Sample " + std::to_string(frame->serial) + " / " + std::to_string(frame->count) + " steps");
        }
        if (frame->breakNode >= 0) {
            std::snprintf(text, sizeof text, "Break #%d = %.9g", frame->breakNode + 1, frame->breakValue);
            note(179, text);
        }
        if (frame->omitted) note(201, "Extra steps " + std::to_string(frame->omitted));
    }
};
} // namespace Editor::Behavior
