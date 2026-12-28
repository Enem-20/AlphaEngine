#pragma once
#include "ShaderGraph.hpp"
#include "GraphViewport.hpp"

namespace Editor::Shaders {
class Canvas {
    static constexpr int width = 144;
    static constexpr int header = 26;
    static constexpr int row = 21;
    static int height(Op op) { return header + row * (spec(op).ports[1].empty() ? 1 : 2) + 5; }
    GraphViewport view_;
    double startX_{}, startY_{};
    bool middle_{};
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
    void resetView() {
        view_ = {};
        drag_ = 0;
    }
    int percent() const { return view_.pixel(100); }
    void focus(const Node& node, Box region) {
        selected = node.id;
        view_.x = region.w * .5 - (node.x + width * .5) * view_.scale;
        view_.y = region.h * .5 - (node.y + height(node.op) * .5) * view_.scale;
    }
    void insert(Graph& graph, Op op, Box region, auto edit) {
        int x = view_.units(region.w * .5 - view_.x) - width / 2;
        int y = view_.units(region.h * .5 - view_.y) - height(op) / 2;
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
        const auto& input = ui.gestures;
        const bool pan = (input.pressed & MiddleButton) && ui.hover(area);
        if (middle_ ? !(input.held & MiddleButton) : !ui.mouse.down) drag_ = 0;
        if (!drag_) view_.navigate(area, ui);
        const auto pointerX = ui.mouse.x, pointerY = ui.mouse.y;
        auto start = [&](int id, double x, double y, bool middle = false) {
            drag_ = id;
            middle_ = middle;
            moved_ = false;
            startX_ = x;
            startY_ = y;
            px_ = pointerX;
            py_ = pointerY;
        };
        if (pan) start(-1, view_.x, view_.y, true);
        if (drag_) {
            const auto dx = ui.mouse.x - px_, dy = ui.mouse.y - py_;
            if (drag_ == -1) {
                view_.x = std::clamp(startX_ + dx, -65536., 65536.);
                view_.y = std::clamp(startY_ + dy, -65536., 65536.);
            } else if (auto* node = graph.get(drag_)) {
                const int x = std::clamp(int(startX_) + view_.units(dx), -32768, 32768);
                const int y = std::clamp(int(startY_) + view_.units(dy), -32768, 32768);
                if (!moved_ && (x != startX_ || y != startY_)) {
                    remember();
                    moved_ = true;
                }
                node->x = x;
                node->y = y;
            }
        }
        ui.region(area, 0, 0, area.w, area.h, [&] {
            const double step = 48 * view_.scale;
            for (double x = std::fmod(view_.x, step); x < area.w; x += step)
                ui.fill({int(std::lround(x)), 0, 1, area.h}, Palette::surface);
            for (double y = std::fmod(view_.y, step); y < area.h; y += step)
                ui.fill({0, int(std::lround(y)), area.w, 1}, Palette::surface);
            auto card = [&](const Node& n) { return view_.project({n.x, n.y, width, height(n.op)}); };
            auto output = [&](const Node& n) { return view_.project({n.x + width - 14, n.y + 6, 13, 14}); };
            auto input = [&](const Node& n, int i) {
                return view_.project({n.x + 1, n.y + header + row * i + 4, 14, 14});
            };
            auto label = [&](Box b, std::string_view value, unsigned color) {
                if (view_.scale >= .55) ui.textWithFont(view_.project(b), value, color, "", 14 * view_.scale);
            };
            auto draw = [&](const Node& n) {
                auto box = card(n);
                ui.fill(box, Palette::panel);
                bool active = n.id == selected;
                ui.fill(view_.project({n.x, n.y, width, header}), active ? Palette::accent : Palette::graphEntry);
                std::string title=n.label.empty() ? (n.op==Op::Subgraph && !n.reference.empty()
                    ? n.reference : std::string(spec(n.op).name)) : n.label;
                label({n.x + 7, n.y, width - 26, header}, title + " " + std::to_string(n.id),
                        Palette::heading);
                ui.outline(box, active ? Palette::focus : Palette::border);
                if (!terminal(n.op)) ui.fill(output(n), wire == n.id ? Palette::warning : Palette::axisZ);
                for (int i = 0; i < 2; ++i) {
                    auto title = spec(n.op).ports[i];
                    if (title.empty()) break;
                    auto port = input(n, i);
                    ui.fill(port, n.inputs[i] ? Palette::axisZ : Palette::border);
                    label({n.x + 20, n.y + header + row * i, width - 25, row}, title, Palette::text);
                }
                if (spec(n.op).ports[0].empty()) {
                    if (n.op == Op::Color) {
                        auto rgb = [&](int i) { return unsigned(std::clamp(n.values[i], 0.f, 1.f) * 255); };
                        ui.rawFill(view_.project({n.x + 6, n.y + header + 4, width - 12, 14}), rgb(0) << 16 | rgb(1) << 8 | rgb(2));
                    } else
                        label({n.x + 6, n.y + header, width - 12, row}, render(n.op) ? "Light camera" : "Input",
                                Palette::secondary);
                }
            };
            for (auto& n : graph.nodes)
                if (render(n.op) == passes)
                    for (int i = 0; i < 2; ++i)
                        if (auto* parent = graph.get(n.inputs[i])) {
                            auto to = input(n, i), from = output(*parent);
                            cable(ui, from.x + from.w / 2, from.y + from.h / 2, to.x + to.w / 2, to.y + to.h / 2,
                                  n.id == selected || parent->id == selected ? Palette::focus : Palette::axisZ);
                        }
            if (auto* n = graph.get(wire)) {
                auto from = output(*n);
                cable(ui, from.x + from.w / 2, from.y + from.h / 2, int(ui.mouse.x), int(ui.mouse.y), Palette::warning);
            }
            for (auto& n : graph.nodes)
                if (render(n.op) == passes && selected != n.id) draw(n);
            auto* active = graph.get(selected);
            if (active && render(active->op) == passes) draw(*active);
            if (pan || !ui.mouse.pressed || !ui.mouse.inside) return;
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
            start(-1, view_.x, view_.y);
        });
    }
};
}
