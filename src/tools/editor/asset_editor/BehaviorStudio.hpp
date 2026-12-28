#pragma once
#include "BehaviorDebugger.hpp"
#include "BehaviorGraph.hpp"
#include "StudioDocument.hpp"

namespace Editor {
class BehaviorStudio {
    StudioDocument<Behavior::Graph> doc_;
    Behavior::Bindings fields_;
    Behavior::Debugger debug_;
    int group_{};
    int selected_{}, output_{-1}, dragging_{-1};
    int panX_{}, panY_{}, dx_{}, dy_{}, first_{};
    bool scrub_{}, moved_{};
    float start_{}, base_{};
    static constexpr int width = 248;
    Behavior::Node createNode(Behavior::Op op, int viewWidth, int viewHeight) {
        // Prefer a visible empty slot. Pan to an unused row when the view fills.
        const auto& nodes = doc_.value.nodes;
        const int columns = std::max(1, (viewWidth - 10) / (width + 36));
        for (int slot = 0; slot <= 4 * Behavior::Graph::limit; ++slot) {
            int x = std::clamp(20 - panX_ + (slot % columns) * (width + 36), -10000, 10000);
            int y = std::clamp(16 - panY_ + (slot / columns) * 126, -10000, 10000);
            if (std::ranges::any_of(nodes,
                                    [&](auto& n) { return std::abs(n.x - x) < width + 22 && std::abs(n.y - y) < 114; }))
                continue;
            if (y + panY_ + 116 > viewHeight) panY_ = std::clamp(viewHeight - 116 - y, -10000, 10000);
            return {op, x, y};
        }
        return {op, std::clamp(16 - panX_, -10000, 10000), std::clamp(16 - panY_, -10000, 10000)};
    }
    static Box input(const Behavior::Node& n, int pin) { return {n.x - 7, n.y + 33 + pin * 22, 16, 16}; }
    static Box output(const Behavior::Node& n) { return {n.x + width - 9, n.y + 33, 16, 16}; }
    static void wire(Surface& ui, Box a, Box b) {
        int x1 = a.x + 8, y1 = a.y + 8, x2 = b.x + 8, y2 = b.y + 8, mid = (x1 + x2) / 2;
        ui.fill({std::min(x1, mid), y1, std::abs(mid - x1) + 2, 2}, Palette::axisZ);
        ui.fill({mid, std::min(y1, y2), 2, std::abs(y2 - y1) + 2}, Palette::axisZ);
        ui.fill({std::min(mid, x2), y2, std::abs(x2 - mid) + 2, 2}, Palette::axisZ);
    }
    void reset() {
        selected_ = output_ = dragging_ = -1;
        first_ = 0;
        scrub_ = false;
    }
    void canvas(Surface& ui, const Alpha::Engine::BehaviorTrace::Sample* sample) {
        using namespace Behavior;
        auto& nodes = doc_.value.nodes;
        if (ui.gestures.held & MiddleButton) {
            panX_ = std::clamp(panX_ + int(ui.gestures.relativeX), -10000, 10000);
            panY_ = std::clamp(panY_ + int(ui.gestures.relativeY), -10000, 10000);
        }
        if (!(ui.gestures.held & LeftButton)) {
            dragging_ = -1;
            scrub_ = false;
        }
        if (dragging_ >= 0) {
            auto& n = nodes[dragging_];
            const int x = std::clamp(int(ui.mouse.x) - dx_, -10000, 10000);
            const int y = std::clamp(int(ui.mouse.y) - dy_, -10000, 10000);
            if (!moved_ && (x != n.x || y != n.y)) {
                doc_.checkpoint();
                moved_ = true;
            }
            n.x = x;
            n.y = y;
        }
        for (auto& n : nodes)
            for (int pin = 0; pin < ops[n.op].pins; ++pin)
                if (n.inputs[pin] >= 0) wire(ui, output(nodes[n.inputs[pin]]), input(n, pin));
        if (output_ >= 0) wire(ui, output(nodes[output_]), {int(ui.mouse.x) - 8, int(ui.mouse.y) - 8, 0, 0});
        for (int i = 0; i < int(nodes.size()); ++i) {
            auto& n = nodes[i];
            auto spec = ops[n.op];
            const int rows = std::max(1, spec.pins) + int(n.op == Repeat);
            Box b{n.x, n.y, width, 60 + (rows - 1) * 22};
            Box title{n.x, n.y, width, 26};
            ui.fill(b, Palette::panel);
            const bool active = sample && sample->hit(i);
            ui.fill(title, active || (!sample && writes(n.op)) ? Palette::graphEntry : Palette::section);
            ui.text({n.x + 10, n.y, width - 15, 26}, spec.title, sample && !active ? Palette::muted : Palette::heading);
            if (active) {
                char text[32];
                std::snprintf(text, sizeof text, "= %.8g", sample->values[i]);
                ui.text({n.x + 103, n.y, width - 110, 26}, text, Palette::heading);
                ui.fill({n.x, n.y + 24, width, 2}, Palette::success);
            }
            if (selected_ == i) ui.outline(b, Palette::focus);
            if (ui.click(b)) {
                selected_ = i;
                first_ = 0;
            }
            if (ui.click(title)) {
                moved_ = false;
                dragging_ = i;
                dx_ = int(ui.mouse.x) - n.x;
                dy_ = int(ui.mouse.y) - n.y;
            }
            if (!writes(n.op)) {
                auto port = output(n);
                ui.fill(port, output_ == i ? Palette::warning : n.op == Function ? Palette::success : Palette::axisZ);
                if (ui.click(port)) output_ = output_ == i ? -1 : i;
            }
            if (usesField(n.op))
                ui.text({n.x + 14, n.y + 31, width - 28, 22}, n.field.empty() ? "Select field" : n.field,
                        fields_.contains(n.field) ? Palette::text : Palette::warning);
            if (n.op == Constant || counted(n.op)) {
                int top = n.y + 28 + (n.op == Repeat ? 44 : 0);
                if (ui.click({n.x, top, width - 10, 28})) {
                    scrub_ = true;
                    moved_ = false;
                    start_ = ui.mouse.x;
                    base_ = n.number;
                }
                if (selected_ == i && scrub_ && (moved_ || ui.mouse.x != start_)) {
                    if (!moved_) {
                        doc_.checkpoint();
                        moved_ = true;
                    }
                    auto distance = ui.mouse.x - start_;
                    n.number = counted(n.op)
                                   ? std::clamp(base_ + std::round(distance * (ui.gestures.shift ? 1.f : .2f)), 1.f,
                                                float(countLimit(n.op)))
                                   : base_ + distance * (ui.gestures.shift ? .001f : .1f);
                }
                char text[48];
                std::snprintf(text, sizeof text, "%.6g   / drag", double(n.number));
                ui.text({n.x + 12, top + 3, width - 26, 22}, text);
            }
            for (int pin = 0; pin < spec.pins; ++pin) {
                Box port = input(n, pin);
                if (ui.click(port) && output_ != i) {
                    if (output_ >= 0 && functionPin(n.op, pin) != (nodes[output_].op == Function)) {
                        doc_.error("Function connects to the green pin of Call or Repeat");
                        output_ = -1;
                        continue;
                    }
                    doc_.checkpoint();
                    n.inputs[pin] = output_;
                    output_ = -1;
                }
                ui.fill(port, functionPin(n.op, pin) ? Palette::success
                              : n.inputs[pin] < 0    ? (optionalPin(n.op, pin) ? Palette::muted : Palette::warning)
                                                     : Palette::axisZ);
                if (!usesField(n.op) || pin != 0) ui.text({port.x + 23, port.y - 3, 195, 22}, spec.labels[pin]);
            }
        }
    }
    void properties(Surface& ui, Box area) {
        using namespace Behavior;
        auto& g = doc_.value;
        ui.fill(area, Palette::panel);
        int x = area.x + 8, y = area.y + 8, w = area.w - 16;
        if (ui.button({x, y, w, 26}, std::string("Phase    ") + phases[g.phase] + "  >")) {
            doc_.checkpoint();
            g.phase = (g.phase + 1) % std::size(phases);
        }
        if (selected_ < 0) {
            ui.text({x, y + 36, w, 26}, "Select a node", Palette::muted);
            return;
        }
        auto& n = g.nodes[selected_];
        ui.text({x, y + 34, w, 24}, ops[n.op].title, Palette::heading);
        if (counted(n.op)) {
            if (ui.button({x, y + 66, 30, 25}, "-", false, n.number > 1)) {
                doc_.checkpoint();
                --n.number;
            }
            if (ui.button({x + w - 30, y + 66, 30, 25}, "+", false, n.number < countLimit(n.op))) {
                doc_.checkpoint();
                ++n.number;
            }
            ui.text({x + 40, y + 66, w - 80, 25},
                    std::to_string(int(n.number)) + (n.op == Repeat ? " iterations" : " updates"));
        }
        auto help = [&](int row, std::string_view text) {
            ui.text({x, y + 64 + row * 23, w, 22}, text, Palette::secondary);
        };
        if (n.op == OnStart) help(0, "First update after scene load.");
        if (n.op == Every) help(2, "True every N system updates.");
        if (n.op == Argument || n.op == Function || n.op == Call || n.op == Repeat) {
            help(2, "Argument feeds the expression.");
            help(3, "Wire its result into Function.");
            help(4, "Connect green pins to call it.");
            help(5, "Repeat feeds each result back.");
        }
        if (n.op == Index) help(0, "Actor index in the scene.");
        if (n.op == SceneSize) help(0, "Number of slots in the scene.");
        if (!usesField(n.op)) return;
        if (peer(n.op)) help(0, n.op == OtherWrite ? "Value, index, then condition" : "Use a zero-based object index");
        int listY = y + 64 + int(peer(n.op)) * 26;
        int rows = std::max(0, (area.y + area.h - listY - 8) / 26);
        first_ = std::clamp(first_ + ui.scroll(area), 0, std::max(0, int(fields_.size()) - rows));
        int row = -first_;
        for (const auto& [field, binding] : fields_) {
            if (row >= rows) break;
            if (row >= 0 && ui.button({x, listY + 26 * row, w, 24}, field, n.field == field) && field != n.field) {
                doc_.checkpoint();
                n.field = field;
            }
            ++row;
        }
    }

  public:
    void trace(std::shared_ptr<Alpha::Engine::BehaviorTrace::Recorder> t) { debug_.trace(std::move(t)); }
    Status open(const std::filesystem::path& root, const std::filesystem::path& path,
                std::span<const ComponentSource> sources, StudioFiles* files = nullptr) {
        doc_.files = files;
        fields_ = Behavior::reflect(sources);
        if (fields_.empty()) return fail("Build Module with a numeric project component first");
        if (!path.empty() && path.parent_path() != root / "src/systems")
            return fail("ECS graphs belong in src/systems");
        auto result =
            doc_.open(root, path, "src/systems", "Behavior", ".ecs.json", Behavior::Graph::parse, "System.hpp");
        if (result && path.empty()) {
            const auto& key = fields_.begin()->first;
            doc_.value.nodes = {{Behavior::Read, 20, 66, {-1, -1, -1}, key},
                                {Behavior::Write, 334, 66, {0, -1, -1}, key}};
        }
        if (result) {
            reset();
            selected_ = doc_.value.nodes.empty() ? -1 : 0;
            if (!path.empty()) debug_.identify(doc_.file, doc_.value);
        }
        return result;
    }
    bool active() const { return doc_.active(); }
    bool dirty() const { return doc_.dirty(); }
    Status save() {
        auto code = Behavior::Compiler::stage(doc_.file, doc_.value, fields_);
        if (!code) return fail(code.error());
        auto result = doc_.commit(doc_.value.encode(), {std::move(*code)});
        if (result) debug_.identify(doc_.file, doc_.value);
        return result;
    }
    void draw(Surface& ui, Window* window) {
        using namespace Behavior;
        if (!doc_.chrome(ui, window, "ECS Graph", [&] { return save(); }, [&] { reset(); })) return;
        if (ui.width < 790 || ui.height < 360) {
            ui.text({16, 70, 650, 24}, "Enlarge the editor to continue");
            return;
        }
        auto& nodes = doc_.value.nodes;
        constexpr const char* groups[]{"Values >", "Logic >", "Scene >"};
        constexpr int perGroup = 8;
        const int step = std::min(90, (ui.width - 218) / perGroup);
        if (ui.button({10, 53, 76, 26}, groups[group_])) group_ = (group_ + 1) % std::size(groups);
        for (int i = group_ * perGroup; i < std::min(int(Count), (group_ + 1) * perGroup); ++i) {
            auto label = (i == Seconds && step < 85) ? "Delta" : ops[i].title;
            if (ui.button({90 + i % perGroup * step, 53, step - 4, 26}, label, false, nodes.size() < Graph::limit)) {
                doc_.checkpoint();
                if (debug_.visible()) debug_.toggle();
                reset();
                selected_ = int(nodes.size());
                Node node = createNode(Op(i), ui.width - 306, ui.height - 169);
                if (usesField(node.op)) node.field = fields_.begin()->first;
                nodes.push_back(std::move(node));
            }
        }
        int tail = 90 + step * perGroup;
        if (ui.button({tail + 62, 53, 58, 26}, "Trace", debug_.visible())) debug_.toggle();
        if (selected_ >= 0 &&
            (ui.button({tail, 53, 58, 26}, "Delete") || (window && window->isKeyPressed(Key::Delete)))) {
            doc_.checkpoint();
            doc_.value.erase(selected_);
            reset();
        }
        Box graph{10, 92, ui.width - 306, ui.height - 169};
        ui.fill(graph, Palette::inset);
        auto sample = debug_.sample(dirty());
        ui.region(graph, -panX_, -panY_, graph.w, graph.h, [&] { canvas(ui, sample); });
        Box area{ui.width - 286, 92, 276, graph.h};
        if (debug_.visible())
            debug_.draw(ui, area, dirty(), selected_);
        else
            properties(ui, area);
        ui.text({12, ui.height - 70, ui.width - 20, 28},
                "Output then input to link   /   Input to disconnect   /   MMB pan "
                "  /   Save generates C++   /   Build Module to run",
                Palette::secondary);
    }
};
} // namespace Editor
