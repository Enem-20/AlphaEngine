#include "BehaviorPause.hpp"
#include <Alpha/Engine/ModalWindow.hpp>
#include <chrono>
#include <thread>
#include <cstdio>

namespace Editor::Behavior {
namespace {
using Alpha::Engine::Key;
using Alpha::Engine::ModalWindow;
using Command = Trace::Command;
using Output = Trace::Output;
using Decision = Trace::Decision;

// No Runtime calls, jobs, project operations or script reloads while the game
// stack is suspended. Only the editor's main thread can open this window.
class PauseWindow {
    static constexpr int width = 512, height = 288;
    static constexpr unsigned panel = 0x1d2836, white = 0xe6eff8, muted = 0x9cb3ca, accent = 0x59e1be;
    static constexpr struct Button {
        const char* text;
        Key key;
        Command command;
    } buttons[]{{"F10  Step", Key::F10, Command::Step}, {"F5  Continue", Key::F5, Command::Continue},
                {"F6  Pause", Key::F6, Command::Pause}, {"Esc  Detach", Key::Escape, Command::Detach}};
    ModalWindow window_;
    int pressed_{-1};
    NodeEdit edit_{};
    std::optional<Decision> decision_;
    std::uint64_t key_{};
    Graph graph_;

    void label(int x, int y, unsigned rgb, const std::string& text) {
        window_.text(x, y, rgb, text.c_str());
    }
    static std::string number(double value) {
        char buffer[40];
        std::snprintf(buffer, sizeof buffer, "%.12g", value);
        return buffer;
    }
    std::string node(unsigned i) const {
        const auto& n = graph_.nodes[i];
        return "#" + std::to_string(i + 1) + " " + ops[n.op].title + (n.field.empty() ? "" : " " + n.field);
    }
    bool draw(const Trace::Sample& sample) {
        window_.clear(0x111923);
        window_.box(0, 0, width, 29, panel);
        window_.box(0, 0, 4, 29, accent);
        label(12, 11, accent, "LIVE   /   ACTOR " + std::to_string(sample.index));
        label(264, 11, white, "UPDATE " + std::to_string(sample.serial) + "   /   STEP " +
                                   std::to_string(sample.count + sample.omitted));
        label(12, 41, white, node(sample.breakNode).substr(0, 61));
        label(12, 58, accent, "Output  " + number(sample.breakValue));
        window_.box(12, 79, 240, 94, panel);
        window_.box(260, 79, 240, 94, panel);
        label(20, 88, muted, "INPUTS  /  LAST VALUE");
        auto& n = graph_.nodes[sample.breakNode];
        if (!ops[n.op].pins) label(20, 109, muted, "No inputs");
        for (int j = 0; j < ops[n.op].pins; ++j) {
            int i = n.inputs[j];
            if (i < 0) continue;
            label(20, 109 + j * 21, white, node(i).substr(0, 13));
            label(134, 109 + j * 21, accent, sample.hit(i) ? number(sample.values[i]).substr(0, 14) : "-");
        }
        label(268, 88, muted, sample.omitted ? "STEP HISTORY FULL" : "PREVIOUS STEPS");
        for (int j = 0; !sample.omitted && j < 4 && j + 1 < int(sample.count); ++j) {
            unsigned i = sample.count - 2 - j;
            const auto& step = sample.steps[i];
            label(268, 105 + j * 16, white, node(step.node).substr(0, 13));
            label(382, 105 + j * 16, accent, number(step.value).substr(0, 14));
        }
        if (edit_.output == Output::ReadOnly) {
            label(12, 190, muted, "Read-only result");
        } else {
            constexpr const char* types[]{"", "0 or 1", "integer", "float", "double"};
            label(12, 188, muted, std::string("Type a replacement (") + types[int(edit_.output)] + ") or leave empty");
            window_.box(12, 203, 488, 22, 0x26364a);
            const bool valid = bool(edit_.submit(Command::Step));
            label(20, 210, valid ? white : 0xff9586, edit_.text + "_" + (valid ? "" : "    Invalid value"));
        }
        label(12, 234, muted, "Step stays on this actor. Esc discards the pending edit.");
        for (int i = 0; i < 4; ++i) {
            const int x = 12 + 124 * i;
            window_.box(x, 252, 116, 25, pressed_ == i ? 0x315367 : i == 0 ? 0x16685e : panel);
            label(x + 10, 261, white, buttons[i].text);
        }
        return window_.present();
    }
    void key(Key code) {
        if (code == Key::Enter || code == Key::NumpadEnter) code = Key::F10;
        for (const auto& button : buttons)
            if (code == button.key) {
                decision_ = edit_.submit(button.command);
                return;
            }
        if (edit_.output == Output::ReadOnly) return;
        auto& text = edit_.text;
        if (code == Key::Backspace && !text.empty()) text.pop_back();
        if (code == Key::Delete) text.clear();
        if (text.size() >= 32) return;
        if (code >= Key::Digit1 && code <= Key::Digit9) text += char('1' + int(code) - int(Key::Digit1));
        if (code >= Key::Numpad1 && code <= Key::Numpad9) text += char('1' + int(code) - int(Key::Numpad1));
        if (code == Key::Digit0 || code == Key::Numpad0) text += '0';
        if (code == Key::Period || code == Key::NumpadPeriod || code == Key::Comma) text += '.';
        if (code == Key::Minus || code == Key::NumpadMinus) text += '-';
        if (code == Key::E) text += 'e';
    }
    void input(const Alpha::Engine::InputEvent& event) {
        using Type = Alpha::Engine::InputEventType;
        if (event.type == Type::KeyDown && !event.repeat) key(event.key);
        if (event.button != Alpha::Engine::MouseButton::Left) return;
        int x = int(event.x) - 12, y = int(event.y);
        int i = x >= 0 && x < 488 && x % 124 < 116 && y >= 252 && y < 277 ? x / 124 : -1;
        if (event.type == Type::MouseDown) pressed_ = i;
        if (event.type == Type::MouseUp) {
            if (i >= 0 && pressed_ == i) decision_ = edit_.submit(buttons[i].command);
            pressed_ = -1;
        }
    }
    Decision wait(std::uint64_t key, const Trace::Sample* sample, Output output) {
        if (!sample || key != key_ || unsigned(sample->breakNode) >= graph_.nodes.size() ||
            !window_.open("AlphaEditor  /  ECS Graph", width, height)) {
            window_.close();
            return {};
        }
        pressed_ = -1;
        edit_ = {output};
        decision_.reset();
        while (!decision_ && draw(*sample)) {
            for (const auto& event : window_.events()) {
                input(event);
                if (decision_) break;
            }
            if (!decision_) std::this_thread::sleep_for(std::chrono::milliseconds(16));
        }
        const auto result = decision_.value_or(Decision{});
        if (result.command != Command::Step) window_.close();
        return result;
    }
  public:
    static Trace::Inspector attach(std::uint64_t key, const Graph& graph) {
        static PauseWindow view;
        view.key_ = key;
        view.graph_ = graph;
        return [](std::uint64_t key, const Trace::Sample* sample, Output output) noexcept -> Decision {
            if (!ModalWindow::onMainThread()) return {};
            return view.wait(key, sample, output);
        };
    }
};
} // namespace
Trace::Inspector attachPauseWindow(std::uint64_t key, const Graph& graph) { return PauseWindow::attach(key, graph); }
} // namespace Editor::Behavior
