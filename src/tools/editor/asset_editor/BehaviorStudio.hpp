#pragma once
#include "BehaviorCanvas.hpp"
#include "BehaviorDebugger.hpp"
#include "BehaviorGraph.hpp"
#include "BehaviorInspector.hpp"
#include "BehaviorWiring.hpp"
#include "GraphInteraction.hpp"
#include "GraphMenu.hpp"
#include "StudioDocument.hpp"

namespace Editor {
class BehaviorStudio {
    friend Status checkBehaviorInteractions(Surface&);
    StudioDocument<Behavior::Graph> doc_;
    Behavior::Bindings fields_;
    Behavior::Debugger debug_;
    Behavior::Inspector inspector_;
    enum class Action { None, Insert, InsertLinked, Duplicate, Delete, Connect, Disconnect, Cancel, Focus, Reset };
    GraphMenu<Action> menu_;
    std::optional<Behavior::WireInsertion> insertion_;
    int menuX_{}, menuY_{};
    static constexpr const char* groups[]{"Values", "Logic", "Scene", "Calls", "Play"};
    static constexpr int starts[]{Behavior::Read, Behavior::OnStart, Behavior::Index, Behavior::Variable,
                                  Behavior::Velocity2D, Behavior::Count};
    int group_{};
    GraphSelection selection_;
    GraphWiring wiring_;
    GraphDrag drag_;
    int selected_{-1}, output_{-1};
    int panX_{}, panY_{}, first_{};
    bool scrub_{};
    float startX_{}, startY_{};
    static constexpr int width = Behavior::CanvasLayout::width;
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
    void cancelGesture() {
        selection_.cancel();
        if (!selection_.contains(selected_)) selected_ = selection_.primary();
        wiring_.cancel();
        drag_.cancel();
        output_ = -1;
    }
    void reset() {
        menu_.close();
        insertion_.reset();
        cancelGesture();
        selection_.clear();
        selected_ = -1;
        first_ = 0;
    }
    auto firstField(Behavior::Op op) const {
        return std::ranges::find_if(fields_, [&](const auto& field) {
            return Behavior::destinationFree(doc_.value, op, field.first);
        });
    }
    bool canAdd(Behavior::Op op) const {
        return Behavior::canPlace(doc_.value, op, inspector_.catalog) &&
               (!Behavior::usesField(op) || firstField(op) != fields_.end());
    }
    void insert(Behavior::Node node) {
        doc_.checkpoint();
        if (debug_.visible()) debug_.toggle();
        reset();
        selected_ = int(doc_.value.nodes.size());
        selection_.only(selected_);
        doc_.value.nodes.push_back(std::move(node));
    }
    void append(Behavior::Node node) {
        using namespace Behavior;
        if (usesField(node.op)) node.field = firstField(node.op)->first;
        if (variable(node.op)) node.field = variableName(doc_.value, node.op, node.kind);
        if (external(node.op))
            for (const auto& [key, sig] : inspector_.catalog.functions)
                if (key.first == node.op && allowedCall(sig, doc_.value.library())) {
                    node.field = key.second;
                    break;
                }
        insert(std::move(node));
    }
    void offerNodes(const Surface& ui, GraphPin fixed, const PointerState& drop) {
        using namespace Behavior;
        if (doc_.value.nodes.size() >= Graph::limit) {
            doc_.notice("Node limit reached");
            return;
        }
        menu_.open(ui, drop);
        menuX_ = int(drop.x);
        menuY_ = int(drop.y);
        const auto& options = insertion_.emplace(fixed, doc_.value, fields_, inspector_.catalog,
                                                 doc_.file.stem().stem().string()).options;
        int index = 0;
        for (int i = 0; i < int(std::size(groups)); ++i)
            menu_.group(groups[i], true, [&](auto add) {
                while (index < int(options.size()) && options[index].node.op < starts[i + 1]) {
                    add(options[index].title, Action::InsertLinked, true, index);
                    ++index;
                }
            });
        if (menu_.empty()) {
            menu_.close();
            doc_.notice("No compatible nodes for this port");
        }
    }
    void insertLinked(int index) {
        const auto fixed = insertion_->fixed;
        auto option = std::move(insertion_->options[index]);
        const Behavior::CanvasLayout::Item origin{};
        const auto anchor = fixed.output() ? origin.input(option.pin) : origin.output();
        option.node.x = std::clamp(menuX_ - anchor.x - anchor.w / 2, -10000, 10000);
        option.node.y = std::clamp(menuY_ - anchor.y - anchor.h / 2, -10000, 10000);
        if (fixed.output()) option.node.inputs[option.pin] = fixed.node;
        insert(std::move(option.node));
        if (fixed.input()) doc_.value.nodes[fixed.node].inputs[fixed.port] = selected_;
    }
    void remove() {
        if (selection_.ids().empty()) return;
        doc_.checkpoint();
        const auto& ids = selection_.ids();
        for (auto it = ids.rbegin(); it != ids.rend(); ++it) doc_.value.erase(*it);
        reset();
    }
    void openMenu(Surface& ui, int hit, int pin) {
        using namespace Behavior;
        menu_.open(ui);
        selected_ = hit;
        if (!selection_.contains(hit)) selection_.only(hit);
        first_ = 0;
        if (output_ >= 0) menu_.add("Cancel connection", Action::Cancel);
        if (hit < 0) {
            menuX_ = std::clamp(int(ui.mouse.x) - width / 2, -10000, 10000);
            menuY_ = std::clamp(int(ui.mouse.y) - 13, -10000, 10000);
            for (int i = 0; i < int(std::size(groups)); ++i)
                menu_.group(groups[i], doc_.value.nodes.size() < Graph::limit, [&](auto add) {
                    for (int j = starts[i]; j < starts[i + 1]; ++j)
                        add(ops[j].title, Action::Insert, canAdd(Op(j)), j);
                });
            menu_.add("Reset view", Action::Reset);
        } else {
            const auto& node = doc_.value.nodes[hit];
            if (pin >= 0 && node.inputs[pin] >= 0)
                menu_.add("Disconnect input", Action::Disconnect, true, {}, pin);
            if (!writes(node.op) && output_ != hit) menu_.add("Connect output", Action::Connect);
            menu_.add("Focus node", Action::Focus);
            menu_.add("Duplicate", Action::Duplicate, canAdd(node.op));
            menu_.add(selection_.ids().size() > 1 ? "Delete selection" : "Delete node", Action::Delete, true, "Del");
        }
    }
    void apply(Surface& ui, GraphMenu<Action>::Choice choice) {
        using namespace Behavior;
        auto& nodes = doc_.value.nodes;
        switch (choice.action) {
        case Action::Insert: append({Op(choice.index), menuX_, menuY_}); break;
        case Action::InsertLinked: insertLinked(choice.index); break;
        case Action::Duplicate: {
            auto copy = nodes[selected_];
            if (copy.op == Store) copy.field = variableName(doc_.value, copy.op, copy.kind);
            if (copy.op == Write || copy.op == OtherWrite) copy.field = firstField(copy.op)->first;
            copy.x = std::min(10000, copy.x + 28);
            copy.y = std::min(10000, copy.y + 118);
            insert(std::move(copy));
            break;
        }
        case Action::Delete: remove(); break;
        case Action::Disconnect:
            rewire({selected_, choice.index}, {}, -1);
            output_ = -1;
            break;
        case Action::Connect: output_ = selected_; break;
        case Action::Cancel: output_ = -1; break;
        case Action::Focus:
            panX_ = std::clamp((ui.width - 306 - width) / 2 - nodes[selected_].x, -10000, 10000);
            panY_ = std::clamp((ui.height - 169 - 60) / 2 - nodes[selected_].y, -10000, 10000);
            break;
        case Action::Reset: panX_ = panY_ = 0; break;
        default: break;
        }
    }
    void rewire(GraphPin detach, GraphPin target, int source) {
        using namespace Behavior;
        auto& graph = doc_.value;
        auto input = [&](GraphPin pin) -> int& { return graph.nodes[pin.node].inputs[pin.port]; };
        if (target.input()) {
            const auto& node = graph.nodes[target.node];
            const auto& catalog = inspector_.catalog;
            const auto kind = resultKind(graph.nodes[source], fields_, catalog);
            if (!accepts(node, target.port, kind, catalog)) {
                doc_.error(std::string("This input expects ") + typeName(inputKind(node, target.port, catalog)));
                return;
            }
            if (graph.dependsOn(source, target.node)) {
                doc_.error("A wire would form a cycle");
                return;
            }
            if (auto* error = WireScope(graph, catalog, graph.nodes[source], node, target.port).check()) {
                doc_.error(error);
                return;
            }
        }
        if ((!target.input() || input(target) == source) &&
            (!detach.input() || detach == target || input(detach) < 0)) return;
        doc_.checkpoint();
        if (detach.input()) input(detach) = -1;
        if (target.input()) input(target) = source;
    }
    void press(const Surface& ui, const Behavior::CanvasLayout& layout) {
        using namespace Behavior;
        startX_ = ui.mouse.hasEdgePositions ? ui.mouse.pressX : ui.mouse.x;
        startY_ = ui.mouse.hasEdgePositions ? ui.mouse.pressY : ui.mouse.y;
        const auto hit = layout.hit(doc_.value, startX_, startY_);
        if (hit.pin.output()) {
            wiring_.output(ui, hit.node, output_);
            return;
        }
        if (hit.pin.input()) {
            const int source = doc_.value.nodes[hit.node].inputs[hit.pin.port];
            if (hit.cable) wiring_.edge(ui, hit.pin, source, hit.moveSource, output_);
            else wiring_.input(ui, hit.pin, source, output_);
            return;
        }
        output_ = -1;
        first_ = 0;
        if (hit.node < 0) {
            selection_.begin(ui);
            return;
        }
        if (!selection_.pick(hit.node, ui)) {
            selected_ = selection_.primary();
            return;
        }
        selected_ = hit.node;
        const auto op = doc_.value.nodes[hit.node].op;
        scrub_ = (op == Constant || op == Integer || counted(op)) &&
                 layout.items[hit.node].number(op).contains(startX_, startY_);
        drag_.begin(ui);
    }
    // Drag previews change only the layout. Esc and lost capture do not need
    // to restore the document, and a committed group move takes one snapshot.
    std::optional<float> updateDrag(const Surface& ui, Behavior::CanvasLayout& layout) {
        using namespace Behavior;
        if (!drag_.active()) return {};
        const auto drop = drag_.update(ui);
        if (!drag_.moved() || drop == GraphDrop::Cancel) return {};
        const auto pointer = GraphDrag::pointer(ui);
        const float distance = pointer.x - startX_;
        const bool apply = drop == GraphDrop::Release;
        auto& nodes = doc_.value.nodes;
        if (scrub_) {
            auto& n = nodes[selected_];
            float value = n.number + distance * (ui.gestures.shift ? .001f : .1f);
            if (counted(n.op))
                value = std::clamp(n.number + std::round(distance * (ui.gestures.shift ? 1.f : .2f)),
                                   1.f, float(countLimit(n.op)));
            else if (n.op == Integer)
                value = std::clamp(n.number + std::round(distance * .2f), -16777216.f, 16777216.f);
            if (apply && value != n.number) {
                doc_.checkpoint();
                n.number = value;
            }
            return value;
        }
        int dx = int(distance), dy = int(pointer.y - startY_);
        for (const int id : selection_.ids()) {
            const auto& n = nodes[id];
            dx = std::clamp(dx, -10000 - n.x, 10000 - n.x);
            dy = std::clamp(dy, -10000 - n.y, 10000 - n.y);
        }
        if (!dx && !dy) return {};
        if (apply) doc_.checkpoint();
        for (const int id : selection_.ids()) {
            auto& box = layout.items[id].body;
            box.x += dx;
            box.y += dy;
            if (apply) {
                nodes[id].x = box.x;
                nodes[id].y = box.y;
            }
        }
        return {};
    }
    void wires(Surface& ui, const Behavior::CanvasLayout& layout) {
        auto line = [&](Box a, Box b) {
            for (auto segment : Behavior::CanvasLayout::segments(a, b)) ui.fill(segment, Palette::axisZ);
        };
        layout.cables(doc_.value, [&](GraphPin pin, Box a, Box b) {
            if (!wiring_.active() || wiring_.original() != pin) line(a, b);
        });
        if (insertion_) {
            const auto fixed = insertion_->fixed;
            const Box drop{menuX_ - 8, menuY_ - 8, 0, 0};
            const auto& item = layout.items[fixed.node];
            if (fixed.output()) line(item.output(), drop);
            else line(drop, item.input(fixed.port));
            return;
        }
        const Box cursor{int(ui.mouse.x) - 8, int(ui.mouse.y) - 8, 0, 0};
        const int source = wiring_.active() ? wiring_.source() : output_;
        if (source >= 0) line(layout.items[source].output(), cursor);
        else if (wiring_.active()) {
            const auto dest = wiring_.destination();
            line(cursor, layout.items[dest.node].input(dest.port));
        }
    }
    void canvas(Surface& ui, const Alpha::Engine::BehaviorTrace::Sample* sample) {
        using namespace Behavior;
        const auto& nodes = doc_.value.nodes;
        CanvasLayout layout(doc_.value, inspector_.catalog, fields_);
        if (ui.gestures.held & MiddleButton) {
            panX_ = std::clamp(panX_ + int(ui.gestures.relativeX), -10000, 10000);
            panY_ = std::clamp(panY_ + int(ui.gestures.relativeY), -10000, 10000);
        } else if (ui.mouse.pressed) {
            press(ui, layout);
        }
        if (wiring_.active()) {
            const auto pointer = GraphDrag::pointer(ui);
            const auto hit = layout.hit(doc_.value, pointer.x, pointer.y);
            wiring_.update(ui, hit.cable ? GraphPin{} : hit.pin, hit.node < 0, output_,
                           [&](GraphPin detach, GraphPin target, int source) { rewire(detach, target, source); },
                           [&](GraphPin fixed, const PointerState& drop) { offerNodes(ui, fixed, drop); });
        }
        const auto preview = updateDrag(ui, layout);
        wires(ui, layout);
        for (int i = 0; i < int(nodes.size()); ++i) {
            const auto& n = nodes[i];
            const auto& spec = ops[n.op];
            const auto& item = layout.items[i];
            const auto* sig = item.signature;
            const Box b = item.body, title = item.title();
            ui.fill(b, Palette::panel);
            const bool active = sample && sample->hit(i);
            ui.fill(title, active || (!sample && writes(n.op)) ? Palette::graphEntry : Palette::section);
            std::string caption = spec.title;
            if ((variable(n.op) || external(n.op)) && !n.field.empty()) caption += "  " + n.field;
            ui.text({b.x + 10, b.y, active ? 91 : width - 15, 26}, caption,
                    sample && !active ? Palette::muted : Palette::heading);
            if (active) {
                char text[32];
                std::snprintf(text, sizeof text, "= %.8g", sample->values[i]);
                ui.text({b.x + 103, b.y, width - 110, 26}, text, Palette::heading);
                ui.fill({b.x, b.y + 24, width, 2}, Palette::success);
            }
            if (selection_.contains(i)) ui.outline(b, Palette::focus);
            if (sample && sample->breakNode == i) ui.fill({b.x, b.y, 5, 26}, Palette::warning);
            if (!writes(n.op)) {
                auto port = item.output();
                auto kind = resultKind(n, fields_, inspector_.catalog);
                ui.fill(port, output_ == i             ? Palette::warning
                              : kind == Kind::Function ? Palette::success
                              : kind == Kind::Boolean  ? Palette::axisY
                              : kind == Kind::Integer  ? Palette::axisX
                                                       : Palette::axisZ);
                if (n.op != Constant && n.op != Integer && !counted(n.op))
                    ui.text({b.x + width - 81, b.y + 30, 66, 22}, typeName(kind), Palette::muted);
            }
            if (n.op == Boolean) ui.text({b.x + 14, b.y + 31, 139, 22}, n.number ? "True" : "False");
            if (external(n.op) && !sig && !item.pins)
                ui.text({b.x + 14, b.y + 31, 139, 22}, "Select function", Palette::warning);
            if (usesField(n.op))
                ui.text({b.x + 14, b.y + 31, writes(n.op) ? width - 28 : width - 102, 22},
                        n.field.empty() ? "Select field" : n.field,
                        fields_.contains(n.field) ? Palette::text : Palette::warning);
            if (n.op == Constant || n.op == Integer || counted(n.op)) {
                const auto value = i == selected_ ? preview.value_or(n.number) : n.number;
                char text[48];
                std::snprintf(text, sizeof text, "%.6g   / drag", double(value));
                ui.text({b.x + 12, item.number(n.op).y + 3, width - 26, 22}, text);
            }
            for (int pin = 0; pin < item.pins; ++pin) {
                Box port = item.input(pin);
                const bool invalid = item.invalid & (1u << pin);
                if (pin >= item.declared && !invalid) continue;
                ui.fill(port, invalid               ? Palette::error
                              : functionPin(n.op, pin) ? Palette::success
                              : n.inputs[pin] < 0    ? (optionalPin(n.op, pin) ? Palette::muted : Palette::warning)
                                                     : Palette::axisZ);
                if (pin >= item.declared) {
                    ui.text({port.x + 23, port.y - 3, 146, 22}, "Removed input", Palette::error);
                    continue;
                }
                if (!usesField(n.op) || pin != 0) {
                    std::string text = sig ? sig->args[pin].second : spec.labels[pin];
                    if (!optionalPin(n.op, pin) || sig)
                        text += "  " + std::string(typeName(inputKind(n, pin, inspector_.catalog)));
                    ui.text({port.x + 23, port.y - 3, !writes(n.op) && pin == 0 ? 146 : 215, 22}, text,
                            invalid ? Palette::error : Palette::text);
                }
            }
        }
        if (selection_.update(ui, [&](auto visit) {
                for (int i = 0; i < int(nodes.size()); ++i) visit(i, layout.items[i].body);
            })) selected_ = selection_.primary();
        if (graphContext(ui)) {
            const auto hit = layout.hit(doc_.value, ui.mouse.x, ui.mouse.y);
            openMenu(ui, hit.node, hit.pin.port);
        }
    }
    void properties(Surface& ui, Box area) {
        using namespace Behavior;
        auto& g = doc_.value;
        ui.fill(area, Palette::panel);
        int x = area.x + 8, y = area.y + 8, w = area.w - 16;
        if (g.library())
            ui.text({x, y, w, 26}, "Subgraph  /  float > float", Palette::heading);
        else if (ui.button({x, y, w, 26}, std::string("Phase    ") + phases[g.phase] + "  >")) {
            doc_.checkpoint();
            g.phase = (g.phase + 1) % std::size(phases);
        }
        if (selected_ < 0) {
            ui.text({x, y + 36, w, 26}, "Select a node", Palette::muted);
            return;
        }
        auto& n = g.nodes[selected_];
        ui.text({x, y + 34, w, 24}, ops[n.op].title, Palette::heading);
        inspector_.draw(ui, doc_, fields_, selected_, area, first_);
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
            if (row >= 0 && ui.button({x, listY + 26 * row, w, 24}, field, n.field == field,
                                      destinationFree(g, n.op, field, &n)) && field != n.field) {
                doc_.checkpoint();
                n.field = field;
            }
            ++row;
        }
    }

  public:
    void trace(std::shared_ptr<Alpha::Engine::BehaviorTrace::Recorder> t, Behavior::Debugger::Attach attach = nullptr) {
        debug_.trace(std::move(t), attach);
    }
    Status open(const std::filesystem::path& root, const std::filesystem::path& path,
                std::span<const ComponentSource> sources, StudioFiles* files = nullptr) {
        doc_.files = files;
        fields_ = Behavior::reflect(sources);
        inspector_.catalog = Behavior::Catalog::scan(root / "src", doc_.storage().read);
        if (!path.empty() && path.parent_path() != root / "src/systems")
            return fail("ECS graphs belong in src/systems");
        auto result =
            doc_.open(root, path, "src/systems", "Behavior", ".ecs.json", Behavior::Graph::parse, "System.hpp");
        if (result && path.empty() && !fields_.empty()) {
            const auto& key = fields_.begin()->first;
            doc_.value.nodes = {{Behavior::Read, 20, 66, {-1, -1, -1}, key},
                                {Behavior::Write, 334, 66, {0, -1, -1}, key}};
        }
        if (result) {
            reset();
            selected_ = doc_.value.nodes.empty() ? -1 : 0;
            selection_.only(selected_);
            if (!path.empty()) debug_.identify(doc_.file, doc_.value);
        }
        return result;
    }
    bool active() const { return doc_.active(); }
    auto editPath() const { return doc_.editPath(); }
    bool dirty() const { return doc_.dirty(); }
    Status save() {
        inspector_.catalog = Behavior::Catalog::scan(doc_.root / "src", doc_.storage().read);
        auto code = Behavior::Compiler::stage(doc_.file, doc_.value, fields_, inspector_.catalog, doc_.storage().read);
        if (!code) return fail(code.error());
        auto result = doc_.commit(doc_.value.encode(), {std::move(*code)});
        if (result) debug_.identify(doc_.file, doc_.value);
        return result;
    }
    bool typing() const { return inspector_.typing(); }
    void draw(Surface& ui, const std::vector<TextInput::Input>& events, Window* window, float) {
        auto choice = menu_.overlay(ui, window, [&](Window* input) { layout(ui, events, input); });
        apply(ui, choice);
        if (!menu_.active()) insertion_.reset();
    }

  private:
    void layout(Surface& ui, const std::vector<TextInput::Input>& events, Window* window) {
        using namespace Behavior;
        if (typing()) {
            inspector_.prompt(ui, doc_, events, window);
            return;
        }
        auto pressed = [&](Key key) {
            return !menu_.active() && ((window && window->isKeyPressed(key)) ||
                std::ranges::any_of(events, [&](const auto& e) { return !e.key.repeat && e.key.scancode == key; }));
        };
        const bool interacting = selection_.active() || drag_.active() || wiring_.active() || output_ >= 0;
        const bool cancel = interacting && pressed(Key::Escape);
        if (cancel) cancelGesture();
        if (!doc_.chrome(ui, cancel ? nullptr : window, "ECS Graph", [&] { return save(); }, [&] { reset(); })) {
            cancelGesture();
            return;
        }
        if (ui.width < 790 || ui.height < 360) {
            cancelGesture();
            ui.text({16, 70, 650, 24}, "Enlarge the editor to continue");
            return;
        }
        constexpr int perGroup = 8;
        const int step = std::min(90, (ui.width - 218) / perGroup);
        if (ui.button({10, 53, 76, 26}, groups[group_])) group_ = (group_ + 1) % std::size(groups);
        for (int i = starts[group_]; i < starts[group_ + 1]; ++i) {
            auto label = (i == Seconds && step < 85) ? "Delta" : ops[i].title;
            if (ui.button({90 + (i - starts[group_]) * step, 53, step - 4, 26}, label, false, canAdd(Op(i))))
                append(createNode(Op(i), ui.width - 306, ui.height - 169));
        }
        int tail = 90 + step * perGroup;
        if (ui.button({tail + 62, 53, 58, 26}, "Trace", debug_.visible())) debug_.toggle();
        if (selected_ >= 0 && (ui.button({tail, 53, 58, 26}, "Delete") || pressed(Key::Delete))) remove();
        Box graph{10, 92, ui.width - 306, ui.height - 169};
        ui.fill(graph, Palette::inset);
        auto sample = debug_.sample(dirty());
        ui.region(graph, -panX_, -panY_, graph.w, graph.h, [&] { canvas(ui, sample); });
        Box area{ui.width - 286, 92, 276, graph.h};
        if (debug_.visible()) {
            debug_.draw(ui, area, dirty(), selected_, &doc_.value);
            const auto focus = debug_.takeFocus();
            if (!dirty() && focus >= 0 && focus < int(doc_.value.nodes.size())) {
                selected_ = focus;
                selection_.only(focus);
                const auto& node = doc_.value.nodes[focus];
                panX_ = std::clamp((graph.w - width) / 2 - node.x, -10000, 10000);
                panY_ = std::clamp((graph.h - 60) / 2 - node.y, -10000, 10000);
            }
        } else
            properties(ui, area);
        ui.text({12, ui.height - 70, ui.width - 20, 28},
                "Drag to select   /   Shift add   /   Ctrl toggle   /   Drag port to create   /   Drop wire on space to detach"
                "   /   Esc cancel   /   MMB pan   /   RMB menu",
                Palette::secondary);
    }
};
} // namespace Editor
