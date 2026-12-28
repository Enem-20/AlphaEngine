#pragma once
#include "ShaderGraph.hpp"
#include "Surface.hpp"

namespace Editor::Shaders {
class Canvas {
    static constexpr int width = 144;
    static constexpr int header = 26;
    static constexpr int row = 21;
    static int height(Op op) { return header + row * (spec(op).ports[1].empty() ? 1 : 2) + 5; }
    int panX_{}, panY_{}, startX_{}, startY_{};
    int drag_{};
    bool moved_{};
    float px_{}, py_{};
    static void cable(Surface& ui, int x, int y, int end, int top, unsigned color) {
        auto h = [&](int a, int b, int t) { ui.fill({std::min(a, b), t - 1, std::abs(a - b) + 2, 2}, color); };
        auto v = [&](int a, int b, int t) { ui.fill({t - 1, std::min(a, b), 2, std::abs(a - b) + 2}, color); };
        if (end - x >= 16) {
            int k = (end + x) / 2;
            h(x, k, y);
            v(y, top, k);
            h(k, end, top);
        } else {
            int k = std::max(y, top) + 50;
            h(x, x + 12, y);
            v(y, k, x + 12);
            h(x + 12, end - 12, k);
            v(k, top, end - 12);
            h(end - 12, end, top);
        }
    }

  public:
    int selected{}, wire{};
    bool passes{};
    void reset(bool tab) {
        *this = {};
        passes = tab;
    }
    void focus(const Node& node, Box region) {
        selected = node.id;
        panX_ = std::max(8, (region.w - width) / 2) - node.x;
        panY_ = std::max(8, (region.h - height(node.op)) / 2) - node.y;
    }
    void insert(Graph& graph, Op op, Box region, auto edit) {
        int x = std::max(12, (region.w - width) / 2) - panX_, y = std::max(12, region.h / 2 - 24) - panY_;
        while (std::ranges::any_of(graph.nodes, [&](auto& n) {
            return render(n.op) == passes && std::abs(n.x - x) < 20 && std::abs(n.y - y) < 20;
        })) {
            y += 28;
            x += 12;
        }
        edit([&] {
            selected = graph.add(op, std::clamp(x, -32768, 32768), std::clamp(y, -32768, 32768));
            if (selected && (op == Op::Shadow || op == Op::Scene || op == Op::Depth)) graph.connectShadowMap();
            if (wire && selected && !spec(op).ports[0].empty()) (void)graph.link(wire, selected, 0);
            wire = 0;
        });
    }
    void draw(Surface& ui, Box area, Graph& graph, std::string& message, auto edit, auto remember) {
        ui.fill(area, Palette::inset);
        if (ui.hover(area)) {
            panX_ = std::clamp(panX_ - ui.horizontal(area) * 36, -32000, 32000);
            panY_ = std::clamp(panY_ - ui.scroll(area) * 36, -32000, 32000);
        }
        if (!ui.mouse.down) drag_ = 0;
        if (drag_) {
            auto x = std::clamp(startX_ + int(ui.mouse.x - px_), -32000, 32000);
            auto y = std::clamp(startY_ + int(ui.mouse.y - py_), -32000, 32000);
            if (drag_ == -1) {
                panX_ = x;
                panY_ = y;
            } else if (auto* node = graph.get(drag_)) {
                if (!moved_ && (x != startX_ || y != startY_)) {
                    remember();
                    moved_ = true;
                }
                node->x = x;
                node->y = y;
            }
        }
        int pressX = int(ui.mouse.x), pressY = int(ui.mouse.y);
        auto start = [&](int id, int x, int y) {
            drag_ = id;
            moved_ = false;
            startX_ = x;
            startY_ = y;
            px_ = pressX;
            py_ = pressY;
        };
        ui.region(area, -panX_, -panY_, area.w, area.h, [&] {
            for (int x = -panX_ - (panX_ > 0 ? 0 : 48); x < area.w - panX_; x += 48)
                ui.fill({x - x % 48, -panY_, 1, area.h}, Palette::surface);
            for (int y = -panY_ - (panY_ > 0 ? 0 : 48); y < area.h - panY_; y += 48)
                ui.fill({-panX_, y - y % 48, area.w, 1}, Palette::surface);
            auto card = [](const Node& n) { return Box{n.x, n.y, width, height(n.op)}; };
            auto output = [](const Node& n) { return Box{n.x + width - 14, n.y + 6, 13, 14}; };
            auto input = [](const Node& n, int i) { return Box{n.x + 1, n.y + header + row * i + 4, 14, 14}; };
            auto draw = [&](const Node& n) {
                auto box = card(n);
                ui.fill(box, Palette::panel);
                bool active = n.id == selected;
                ui.fill({n.x, n.y, width, header}, active ? Palette::accent : Palette::graphEntry);
                ui.text({n.x + 7, n.y, width - 26, header}, std::string(spec(n.op).name) + " " + std::to_string(n.id),
                        Palette::heading);
                ui.outline(box, active ? Palette::focus : Palette::border);
                if (!terminal(n.op)) ui.fill(output(n), wire == n.id ? Palette::warning : Palette::axisZ);
                for (int i = 0; i < 2; ++i) {
                    auto title = spec(n.op).ports[i];
                    if (title.empty()) break;
                    auto port = input(n, i);
                    ui.fill(port, n.inputs[i] ? Palette::axisZ : Palette::border);
                    ui.text({port.x + 19, port.y - 4, width - 25, row}, title, Palette::text);
                }
                if (spec(n.op).ports[0].empty()) {
                    if (n.op == Op::Color) {
                        auto rgb = [&](int i) { return unsigned(std::clamp(n.values[i], 0.f, 1.f) * 255); };
                        ui.rawFill({n.x + 6, n.y + header + 4, width - 12, 14}, rgb(0) << 16 | rgb(1) << 8 | rgb(2));
                    } else
                        ui.text({n.x + 6, n.y + header, width - 12, row}, render(n.op) ? "Light camera" : "Input",
                                Palette::secondary);
                }
            };
            for (auto& n : graph.nodes)
                if (render(n.op) == passes)
                    for (int i = 0; i < 2; ++i)
                        if (auto* parent = graph.get(n.inputs[i])) {
                            auto to = input(n, i), from = output(*parent);
                            cable(ui, from.x + 7, from.y + 7, to.x + 7, to.y + 7,
                                  n.id == selected || parent->id == selected ? Palette::focus : Palette::axisZ);
                        }
            if (auto* n = graph.get(wire)) {
                auto from = output(*n);
                cable(ui, from.x + 7, from.y + 7, int(ui.mouse.x), int(ui.mouse.y), Palette::warning);
            }
            for (auto& n : graph.nodes)
                if (render(n.op) == passes && selected != n.id) draw(n);
            auto* active = graph.get(selected);
            if (active && render(active->op) == passes) draw(*active);
            if (!ui.mouse.pressed || !ui.mouse.inside) return;
            auto hit = [&](const Node& n) {
                if (render(n.op) != passes || !ui.hover(card(n))) return false;
                selected = n.id;
                if (!terminal(n.op) && ui.hover(output(n))) {
                    wire = wire == n.id ? 0 : n.id;
                    return true;
                }
                for (int i = 0; i < 2; ++i) {
                    if (spec(n.op).ports[i].empty() || !ui.hover(input(n, i))) continue;
                    edit([&] {
                        if (auto status = graph.link(wire, n.id, i); !status)
                            message = status.error();
                        else {
                            wire = 0;
                            message.clear();
                        }
                    });
                    return true;
                }
                start(n.id, n.x, n.y);
                return true;
            };
            if (active && hit(*active)) return;
            for (auto it = graph.nodes.rbegin(); it != graph.nodes.rend(); ++it)
                if (hit(*it)) return;
            wire = selected = 0;
            start(-1, panX_, panY_);
        });
    }
};
}
