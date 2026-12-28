#pragma once
#include "BehaviorProgram.hpp"
#include "Surface.hpp"
#include <cstdio>
#include <memory>
#include <optional>

namespace Editor::Behavior {
class Debugger {
    using Trace = Alpha::Engine::BehaviorTrace;
    std::shared_ptr<Trace::Recorder> trace_;
    std::optional<std::uint64_t> signature_;
    unsigned offset_{};
    int filter_{-1};
    bool visible_{};

  public:
    void trace(std::shared_ptr<Trace::Recorder> t) { trace_ = std::move(t); }
    void identify(const std::filesystem::path& path, const Graph& graph) {
        signature_.reset();
        offset_ = 0;
        if (!trace_) return;
        auto id = Program::signature(graph, path.stem().stem().string());
        if (!id) return;
        std::uint64_t key{};
        if (auto result = std::from_chars(id->data(), id->data() + id->size(), key, 16); result.ec == std::errc{})
            signature_ = key;
        visible_ = signature_ && trace_->size(*signature_);
    }
    bool visible() const { return visible_; }
    void toggle() { visible_ = !visible_; }
    const Trace::Sample* sample(bool dirty) const {
        if (!visible_ || dirty || !signature_) return nullptr;
        return trace_->recent(*signature_, offset_);
    }
    void draw(Surface& ui, Box area, bool dirty, int selected) {
        int x = area.x + 8, y = area.y + 8, w = area.w - 16;
        ui.fill(area, Palette::panel);
        ui.text({x, y, w, 24}, "Play capture", Palette::heading);
        auto hint = [&](int row, const std::string& text) {
            ui.text({x, y + 30 + row * 22, w, 22}, text, Palette::secondary);
        };
        if (!trace_ || !signature_ || dirty) {
            hint(0, "Save and build the module.");
            hint(1, "Then reopen this graph.");
            return;
        }
        const auto key = *signature_;
        const bool armed = trace_->recording(key);
        if (ui.button({x, y + 31, 27, 24}, "-", false, !armed && filter_ >= 0))
            filter_ = std::max(-1, filter_ - (ui.gestures.shift ? 10 : 1));
        std::string filter = filter_ < 0 ? "All actors" : "Actor index " + std::to_string(filter_);
        ui.text({x + 36, y + 31, w - 70, 24}, filter);
        if (ui.button({x + w - 27, y + 31, 27, 24}, "+", false, !armed && filter_ < 1000000))
            filter_ += ui.gestures.shift ? 10 : 1;
        if (ui.button({x, y + 60, w, 26}, armed ? "Stop recording" : "Arm next Play", armed)) {
            if (armed)
                trace_->stop();
            else {
                trace_->arm(key, filter_);
                offset_ = 0;
            }
        }
        auto* frame = sample(false);
        if (!frame) {
            hint(3, armed ? "Close, Play, then Stop." : "Build Module before arming.");
            hint(4, armed ? "Reopen the graph for results." : "Arm after each rebuild.");
            hint(5, "Keeps 16 latest actor updates.");
            return;
        }
        const auto count = trace_->size(key);
        if (ui.button({x, y + 94, 58, 24}, "Older", false, offset_ + 1 < count)) ++offset_;
        if (ui.button({x + w - 58, y + 94, 58, 24}, "Newer", false, offset_ > 0)) --offset_;
        frame = sample(false);
        ui.text({x + 68, y + 94, w - 132, 24}, "Sample " + std::to_string(frame->serial), Palette::heading);
        hint(5, "Actor index " + std::to_string(frame->index));
        if (selected < 0)
            hint(6, "Select a node to inspect.");
        else if (!frame->hit(selected))
            hint(6, "Node did not run.");
        else {
            char text[48];
            std::snprintf(text, sizeof text, "Value %.12g", frame->values[selected]);
            hint(6, text);
        }
    }
};
} // namespace Editor::Behavior
