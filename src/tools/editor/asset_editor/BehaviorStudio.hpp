#pragma once
#include "BehaviorGraph.hpp"
#include "StudioDocument.hpp"

namespace Editor {
class BehaviorStudio {
    StudioDocument<Behavior::Graph> doc_;
    Behavior::Bindings fields_;
    int selected_{}, output_{-1}, dragging_{-1};
    int panX_{}, panY_{}, dx_{}, dy_{}, first_{};
    bool scrub_{}, moved_{};
    float start_{}, base_{};
    static constexpr int width = 248;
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
    void canvas(Surface& ui) {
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
            Box b{n.x, n.y, width, 60 + std::max(0, spec.pins - 1) * 22};
            Box title{n.x, n.y, width, 26};
            ui.fill(b, Palette::panel);
            ui.fill(title, n.op == Write ? Palette::graphEntry : Palette::section);
            ui.text({n.x + 10, n.y, width - 15, 26}, spec.title, Palette::heading);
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
            if (n.op != Write) {
                auto port = output(n);
                ui.fill(port, output_ == i ? Palette::warning : Palette::axisZ);
                if (ui.click(port)) output_ = output_ == i ? -1 : i;
            }
            if (n.op == Read || n.op == Write)
                ui.text({n.x + 14, n.y + 31, width - 28, 22}, n.field.empty() ? "Select field" : n.field,
                        fields_.contains(n.field) ? Palette::text : Palette::warning);
            if (n.op == Constant) {
                if (ui.click({n.x, n.y + 28, width - 10, 28})) {
                    scrub_ = true;
                    moved_ = false;
                    start_ = ui.mouse.x;
                    base_ = n.number;
                }
                if (selected_ == i && scrub_ && ui.mouse.x != start_) {
                    if (!moved_) {
                        doc_.checkpoint();
                        moved_ = true;
                    }
                    n.number = base_ + (ui.mouse.x - start_) * (ui.gestures.shift ? .001f : .1f);
                }
                char text[48];
                std::snprintf(text, sizeof text, "%.6g   / drag", double(n.number));
                ui.text({n.x + 12, n.y + 31, width - 26, 22}, text);
            }
            for (int pin = 0; pin < spec.pins; ++pin) {
                Box port = input(n, pin);
                if (ui.click(port) && output_ != i) {
                    doc_.checkpoint();
                    n.inputs[pin] = output_;
                    output_ = -1;
                }
                ui.fill(port, n.inputs[pin] < 0 ? Palette::warning : Palette::axisZ);
                if (n.op != Write)
                    ui.text({port.x + 23, port.y - 3, 125, 22}, n.op == Choose ? (pin == 0   ? "Condition"
                                                                                  : pin == 1 ? "True"
                                                                                             : "False")
                                                                               : (pin == 0 ? "A" : "B"));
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
        if (n.op != Read && n.op != Write) return;
        int rows = std::max(0, (area.h - 80) / 26);
        first_ = std::clamp(first_ + ui.scroll(area), 0, std::max(0, int(fields_.size()) - rows));
        int row = -first_;
        for (const auto& [field, binding] : fields_) {
            if (row >= rows) break;
            if (row >= 0 && ui.button({x, y + 64 + 26 * row, w, 24}, field, n.field == field) && field != n.field) {
                doc_.checkpoint();
                n.field = field;
            }
            ++row;
        }
    }

  public:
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
        if (result && doc_.value.nodes.empty()) reset();
        return result;
    }
    bool active() const { return doc_.active(); }
    bool dirty() const { return doc_.dirty(); }
    Status save() {
        auto code = Behavior::Compiler::stage(doc_.file, doc_.value, fields_);
        if (!code) return fail(code.error());
        return doc_.commit(doc_.value.encode(), {std::move(*code)});
    }
    void draw(Surface& ui, Window* window) {
        using namespace Behavior;
        if (!doc_.chrome(ui, window, "ECS Graph", [&] { return save(); }, [&] { reset(); })) return;
        if (ui.width < 790 || ui.height < 360) {
            ui.text({16, 70, 650, 24}, "Enlarge the editor to continue");
            return;
        }
        auto& nodes = doc_.value.nodes;
        for (int i = 0; i < Count; ++i) {
            if (ui.button({10 + i * 84, 53, 80, 26}, ops[i].title, false, nodes.size() < Graph::limit)) {
                doc_.checkpoint();
                reset();
                selected_ = int(nodes.size());
                Node node{Op(i), 20 - panX_ + (selected_ % 2) * 314, 166 - panY_ + (selected_ % 3) * 118};
                node.x = std::clamp(node.x, -10000, 10000);
                node.y = std::clamp(node.y, -10000, 10000);
                if (i == Write || i == Read) node.field = fields_.begin()->first;
                nodes.push_back(std::move(node));
            }
        }
        if (selected_ >= 0 &&
            (ui.button({688, 53, 82, 26}, "Delete") || (window && window->isKeyPressed(Key::Delete)))) {
            doc_.checkpoint();
            doc_.value.erase(selected_);
            reset();
        }
        Box graph{10, 92, ui.width - 306, ui.height - 169};
        ui.fill(graph, Palette::inset);
        ui.region(graph, -panX_, -panY_, graph.w, graph.h, [&] { canvas(ui); });
        properties(ui, {ui.width - 286, 92, 276, graph.h});
        ui.text({12, ui.height - 70, ui.width - 20, 28},
                "Output then input to link   /   Input to disconnect   /   MMB pan "
                "  /   Save generates C++   /   Build Module to run",
                Palette::secondary);
    }
};
} // namespace Editor
