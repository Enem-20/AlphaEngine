#pragma once
#include "ShaderNodes.hpp"
#include "GraphViewport.hpp"
#include "GraphMenu.hpp"

namespace Editor::Shaders {
class Canvas {
  public:
    enum class Action { None, Insert, InsertLinked, Label, Duplicate, Delete, Connect, Disconnect, Cancel, Focus, Output, Reset };
    GraphMenu<Action> menu;

  private:
    Box context_{};
    GraphPin fixed_;
    std::vector<WireNode> suggestions_;
    static constexpr int width = 144;
    static constexpr int header = 26;
    static constexpr int row = 21;
    static int height(Op op) { return header + row * (spec(op).ports[1].empty() ? 1 : 2) + 5; }
    static Box socket(int port, int x = 0, int y = 0) {
        if (port < 0) return {x + width - 14, y + 6, 13, 14};
        return {x + 1, y + header + row * port + 4, 14, 14};
    }
    GraphViewport view_;
    GraphSelection selection_;
    GraphWiring wiring_;
    double startX_{}, startY_{};
    int drag_{};
    bool moved_{};
    float px_{}, py_{};
    void select(int id) {
        selected = id;
        if (id) selection_.only(id);
        else selection_.clear();
    }
    void move(Graph& graph, const Node& anchor, int x, int y, auto remember) {
        int dx = x - anchor.x, dy = y - anchor.y;
        if (!dx && !dy) return;
        for (const auto& n : graph.nodes) if (selection_.contains(n.id)) {
            dx = std::clamp(dx, -32768 - n.x, 32768 - n.x);
            dy = std::clamp(dy, -32768 - n.y, 32768 - n.y);
        }
        if (!dx && !dy) return;
        if (!moved_) remember();
        moved_ = true;
        for (auto& n : graph.nodes) if (selection_.contains(n.id)) {
            n.x += dx;
            n.y += dy;
        }
    }
    static Status rewire(Graph& graph, GraphPin detach, GraphPin target, int source) {
        // link() checks port compatibility and rolls back cycles. Don't remove
        // the original edge until the destination has accepted the source.
        if (target.input()) {
            if (auto status = graph.link(source, target.node, target.port); !status) return status;
        }
        if (detach.input() && detach != target) return graph.link(0, detach.node, detach.port);
        return {};
    }
    static bool cable(Surface& ui, int x, int y, int end, int top, unsigned color) {
        bool hit{};
        auto h = [&](int a, int b, int t) { hit |= graphStroke(ui, {std::min(a, b), t - 1, std::abs(a - b) + 2, 2}, color); };
        auto v = [&](int a, int b, int t) { hit |= graphStroke(ui, {t - 1, std::min(a, b), 2, std::abs(a - b) + 2}, color); };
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
        return hit;
    }
    void openAt(const Surface& ui, const PointerState& mouse) {
        context_ = {view_.units(mouse.x - view_.x), view_.units(mouse.y - view_.y), ui.width, ui.height};
        menu.open(ui, mouse);
        suggestions_.clear();
    }
    void linkedChoices(const Graph& graph, GraphPin fixed) {
        fixed_ = fixed;
        WireNode::choices(graph, fixed, [&](WireNode choice) {
            menu.add(spec(choice.op).name, Action::InsertLinked, true, choice.inputName(), int(suggestions_.size()));
            suggestions_.push_back(choice);
        });
        if (suggestions_.empty())
            menu.add(graph.nodes.size() >= Graph::limit ? "Node limit reached" : "No compatible nodes", Action::None, false);
    }
    void offerNodes(const Surface& ui, const Graph& graph, GraphPin fixed, const PointerState& drop) {
        openAt(ui, drop);
        linkedChoices(graph, fixed);
    }
    void openMenu(Surface& ui, const Graph& graph, int id, int port) {
        openAt(ui, ui.mouse);
        if (selection_.contains(id)) selected = id;
        else select(id);
        if (wire) menu.add("Cancel connection", Action::Cancel, true, "Esc");
        if (auto* n = graph.get(id)) {
            if (port >= 0 && n->inputs[port]) menu.add("Disconnect input", Action::Disconnect, true, {}, port);
            if (!terminal(n->op) && wire != id) menu.add("Connect output", Action::Connect);
            menu.add("Focus node", Action::Focus);
            menu.add("Edit label", Action::Label);
            menu.add("Duplicate", Action::Duplicate, canAdd(graph, n->op));
            menu.add(selection_.ids().size() > 1 ? "Delete selection" : "Delete node", Action::Delete,
                     !terminal(n->op) || selection_.ids().size() > 1, "Del");
        } else if (wire) {
            linkedChoices(graph, {wire});
        } else {
            for (auto group : nodeGroups(passes)) {
                if (passes) group.each([&](Op op) {
                    menu.add(spec(op).name, Action::Insert, canAdd(graph, op), {}, int(op));
                });
                else menu.group(group.title, graph.nodes.size() < Graph::limit, [&](auto add) {
                    group.each([&](Op op) { add(spec(op).name, Action::Insert, canAdd(graph, op), int(op)); });
                });
            }
            menu.add("Go to output", Action::Output);
            menu.add("Reset view", Action::Reset);
        }
    }

  public:
    int selected{}, wire{};
    bool passes{};
    bool multiple() const { return selection_.ids().size() > 1; }
    bool connecting() const { return wire || wiring_.active(); }
    bool cancel() {
        if (!connecting() && !selection_.active()) return false;
        if (selection_.active()) {
            selection_.cancel();
            selected = selection_.primary(0);
        }
        wiring_.cancel();
        wire = 0;
        return true;
    }
    void clearSelection() {
        cancel();
        select(0);
        drag_ = 0;
    }
    void removeSelection(Graph& graph) {
        if (selection_.contains(selected)) {
            for (int id : selection_.ids()) graph.remove(id);
        } else graph.remove(selected);
        clearSelection();
    }
    static bool canAdd(const Graph& graph, Op op) {
        return !terminal(op) && graph.canAdd(op);
    }
    void reset(bool tab) {
        *this = {};
        passes = tab;
    }
    void resetView() {
        if (selection_.active()) cancel();
        view_ = {};
        drag_ = 0;
    }
    int percent() const { return view_.pixel(100); }
    void focus(const Node& node, Box region) {
        select(node.id);
        view_.x = region.w * .5 - (node.x + width * .5) * view_.scale;
        view_.y = region.h * .5 - (node.y + height(node.op) * .5) * view_.scale;
    }
    void insert(Graph& graph, Op op, Box region, auto edit, int port = 0) {
        int x = view_.units(region.w * .5 - view_.x) - width / 2;
        int y = view_.units(region.h * .5 - view_.y) - height(op) / 2;
        const WireNode choice{op, port};
        insertAt(graph, op, x, y, edit, wire ? &choice : nullptr, {wire});
    }
    void insertAt(Graph& graph, Op op, int x, int y, auto edit, const WireNode* suggestion, GraphPin fixed) {
        if (suggestion ? !suggestion->available(graph, fixed) : wire || !canAdd(graph, op)) return;
        while (std::ranges::any_of(graph.nodes, [&](auto& n) {
            return render(n.op) == passes && std::abs(n.x - x) < 20 && std::abs(n.y - y) < 20;
        })) {
            y += 28;
            x += 12;
        }
        x = std::clamp(x, -32768, 32768);
        y = std::clamp(y, -32768, 32768);
        edit([&] {
            const int id = suggestion ? suggestion->insert(graph, fixed, x, y) : graph.add(op, x, y);
            if (!id) return;
            select(id);
            if (op == Op::Shadow || op == Op::Scene || op == Op::Depth) graph.connectShadowMap();
            wire = 0;
        });
    }
    void apply(GraphMenu<Action>::Choice choice, Graph& graph, auto edit) {
        auto* n = graph.get(selected);
        switch (choice.action) {
        case Action::Insert:
        case Action::InsertLinked: {
            const bool linked = choice.action == Action::InsertLinked;
            if (linked && unsigned(choice.index) >= suggestions_.size()) return;
            const auto* suggestion = linked ? &suggestions_[choice.index] : nullptr;
            const Op op = suggestion ? suggestion->op : Op(choice.index);
            const Box anchor = suggestion ? socket(suggestion->port) : Box{0, 0, width, height(op)};
            insertAt(graph, op, context_.x - anchor.x - anchor.w / 2,
                     context_.y - anchor.y - anchor.h / 2, edit, suggestion, fixed_);
            break;
        }
        case Action::Output:
            if (auto* output = graph.first(passes ? Op::Screen : Op::Material)) focus(*output, context_);
            break;
        case Action::Reset: resetView(); break;
        case Action::Cancel: cancel(); break;
        case Action::Focus: if (n) focus(*n, context_); break;
        case Action::Connect: if (n) wire = selected; break;
        case Action::Disconnect:
            if (n) edit([&] { (void)graph.link(0, selected, choice.index); wire = 0; });
            break;
        case Action::Duplicate:
            if (n && canAdd(graph, n->op)) edit([&] {
                auto copy = *n;
                copy.x = std::min(copy.x + 24, 32768);
                copy.y = std::min(copy.y + height(copy.op) + 12, 32768);
                select(copy.id = graph.add(copy.op, copy.x, copy.y));
                graph.nodes.back() = std::move(copy);
                wire = 0;
            });
            break;
        default: break;
        }
    }
    void draw(Surface& ui, Box area, Graph& graph, std::string& message, auto edit, auto remember) {
        ui.fill(area, Palette::inset);
        const auto& input = ui.gestures;
        const bool pan = (input.pressed & MiddleButton) && ui.hover(area);
        if (drag_ < 0 ? !(input.held & MiddleButton) : !ui.mouse.down && !ui.mouse.released) drag_ = 0;
        if (!drag_ && !selection_.active() && !wiring_.active()) view_.navigate(area, ui);
        if (selected && !selection_.contains(selected)) select(selected);
        const auto startPointer = pan ? ui.mouse : GraphDrag::pressPointer(ui);
        auto start = [&](int id, double x, double y) {
            drag_ = id;
            moved_ = false;
            startX_ = x;
            startY_ = y;
            px_ = startPointer.x;
            py_ = startPointer.y;
        };
        if (pan) {
            if (selection_.active() || wiring_.active()) cancel();
            start(-1, view_.x, view_.y);
        }
        if (drag_) {
            const auto end = drag_ < 0 ? ui.mouse : GraphDrag::pointer(ui);
            const auto dx = end.x - px_, dy = end.y - py_;
            if (drag_ == -1) {
                view_.x = std::clamp(startX_ + dx, -65536., 65536.);
                view_.y = std::clamp(startY_ + dy, -65536., 65536.);
            } else if (auto* node = graph.get(drag_)) {
                move(graph, *node, int(startX_) + view_.units(dx), int(startY_) + view_.units(dy), remember);
                if (!ui.mouse.down) drag_ = 0;
            }
        }
        ui.region(area, 0, 0, area.w, area.h, [&] {
            const double step = 48 * view_.scale;
            for (double x = std::fmod(view_.x, step); x < area.w; x += step)
                ui.fill({int(std::lround(x)), 0, 1, area.h}, Palette::surface);
            for (double y = std::fmod(view_.y, step); y < area.h; y += step)
                ui.fill({0, int(std::lround(y)), area.w, 1}, Palette::surface);
            auto card = [&](const Node& n) { return view_.project({n.x, n.y, width, height(n.op)}); };
            auto output = [&](const Node& n) { return view_.project(socket(-1, n.x, n.y)); };
            auto input = [&](const Node& n, int i) { return view_.project(socket(i, n.x, n.y)); };
            auto label = [&](Box b, std::string_view value, unsigned color) {
                if (view_.scale >= .55) ui.textWithFont(view_.project(b), value, color, "", 14 * view_.scale);
            };
            auto draw = [&](const Node& n) {
                auto box = card(n);
                ui.fill(box, Palette::panel);
                bool active = selection_.contains(n.id);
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
            const auto pointer = GraphDrag::pointer(ui);
            const bool begin = ui.mouse.pressed && !wiring_.active() && !selection_.active();
            if (begin) ui.mouse = GraphDrag::pressPointer(ui);
            else if (wiring_.active()) ui.mouse = pointer;
            GraphPin edge;
            bool moveSource{};
            for (auto& n : graph.nodes)
                if (render(n.op) == passes)
                    for (int i = 0; i < 2; ++i)
                        if (auto* parent = graph.get(n.inputs[i])) {
                            if (wiring_.active() && wiring_.original() == GraphPin{n.id, i}) continue;
                            auto to = input(n, i), from = output(*parent);
                            if (cable(ui, from.x + from.w / 2, from.y + from.h / 2, to.x + to.w / 2, to.y + to.h / 2,
                                      selection_.contains(n.id) || selection_.contains(parent->id) ? Palette::focus : Palette::axisZ)) {
                                edge = {n.id, i};
                                moveSource = closerToSource(ui, from, to);
                            }
                        }
            if (auto* n = graph.get(wiring_.active() ? wiring_.source() : wire)) {
                auto from = output(*n);
                cable(ui, from.x + from.w / 2, from.y + from.h / 2, int(ui.mouse.x), int(ui.mouse.y), Palette::warning);
            } else if (wiring_.active()) {
                auto fixed = wiring_.destination();
                if (auto* dest = graph.get(fixed.node)) {
                    auto to = input(*dest, fixed.port);
                    cable(ui, int(ui.mouse.x), int(ui.mouse.y), to.x + to.w / 2, to.y + to.h / 2, Palette::warning);
                }
            }
            for (auto& n : graph.nodes)
                if (render(n.op) == passes && selected != n.id) draw(n);
            auto* active = graph.get(selected);
            if (active && render(active->op) == passes) draw(*active);

            auto marquee = [&] {
                return selection_.update(ui, [&](auto add) {
                    for (const auto& n : graph.nodes) if (render(n.op) == passes) add(n.id, card(n));
                });
            };
            if (marquee()) {
                selected = selection_.primary(0);
                return;
            }
            const bool context = graphContext(ui) && !drag_;
            if (pan || drag_ || !(ui.mouse.pressed || context || wiring_.active())) return;
            auto atCursor = [&] {
                auto hit = [&](const Node& n) { return render(n.op) == passes && ui.hover(card(n)); };
                Node* node = active && hit(*active) ? active : nullptr;
                for (auto it = graph.nodes.rbegin(); !node && it != graph.nodes.rend(); ++it)
                    if (hit(*it)) node = &*it;
                GraphPin port;
                if (node) {
                    if (!terminal(node->op) && ui.hover(output(*node))) port = {node->id};
                    for (int i = 0; i < 2; ++i)
                        if (!spec(node->op).ports[i].empty() && ui.hover(input(*node, i))) port = {node->id, i};
                }
                return std::pair{node, port};
            };
            auto [node, port] = atCursor();
            if (context) {
                if (wiring_.active()) { cancel(); return; }
                return openMenu(ui, graph, node ? node->id : std::max(edge.node, 0), node ? port.port : edge.port);
            }

            int picked = wire ? wire : -1;
            if (begin) {
                if (!ui.mouse.inside) return;
                if (port.output()) {
                    select(node->id);
                    wiring_.output(ui, node->id, picked);
                } else if (port.input()) {
                    select(node->id);
                    const int old = node->inputs[port.port];
                    wiring_.input(ui, port, old ? old : -1, picked);
                } else if (node) {
                    if (selection_.pick(node->id, ui)) {
                        selected = node->id;
                        start(node->id, node->x, node->y);
                    } else selected = selection_.primary(0);
                    return;
                } else if (edge.input()) {
                    select(edge.node);
                    wiring_.edge(ui, edge, graph.get(edge.node)->inputs[edge.port], moveSource, picked);
                } else {
                    wire = 0;
                    selection_.begin(ui);
                    ui.mouse = pointer;
                    marquee();
                    selected = selection_.primary(0);
                    return;
                }
                ui.mouse = pointer;
                if (pointer.released && !pointer.down) {
                    auto drop = atCursor();
                    node = drop.first;
                    port = drop.second;
                    edge = {};
                }
            }
            if (wiring_.active() && port.node >= 0)
                ui.outline(port.input() ? input(*node, port.port) : output(*node), Palette::focus);
            wiring_.update(ui, port, !node && !edge.input(), picked, [&](GraphPin old, GraphPin next, int from) {
                edit([&] {
                    auto status = rewire(graph, old, next, from);
                    if (!status) message = status.error();
                    else {
                        select(next.input() ? next.node : old.node);
                        message.clear();
                    }
                });
            }, [&](GraphPin fixed, const PointerState& drop) { offerNodes(ui, graph, fixed, drop); });
            wire = std::max(0, picked);
        });
    }
};
}
