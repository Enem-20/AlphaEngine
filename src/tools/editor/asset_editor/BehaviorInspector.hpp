#pragma once
#include "BehaviorRules.hpp"
#include "StudioDocument.hpp"
#include "TextInput.hpp"

namespace Editor::Behavior {
class Inspector {
    CodeDocument text_;
    int left_{}, editing_{-1};
    std::string error_;
    void edit(const Node& n, int index) {
        text_.move(0);
        text_.move(text_.text.size(), true);
        text_.replace(n.field);
        text_.move(0);
        text_.move(text_.text.size(), true);
        left_ = 0;
        editing_ = index;
        error_.clear();
    }
    void invalidWires(StudioDocument<Graph>& doc, const Bindings& fields, int index, auto visit) const {
        const bool library = doc.value.library();
        for (auto& target : doc.value.nodes)
            for (int pin = 0; pin < int(target.inputs.size()); ++pin)
                if ((&target == &doc.value.nodes[index] || target.inputs[pin] == index) &&
                    invalidCallWire(doc.value, library, fields, catalog, target, pin))
                    visit(target.inputs[pin]);
    }

  public:
    Catalog catalog;
    bool typing() const { return editing_ >= 0; }
    void prompt(Surface& ui, StudioDocument<Graph>& doc, const std::vector<TextInput::Input>& events, Window* window) {
        auto& n = doc.value.nodes[editing_];
        bool apply = false;
        for (const auto& event : events) {
            if (event.key.scancode == Key::Escape) {
                editing_ = -1;
                return;
            }
            if (event.key.scancode == Key::Enter) {
                apply = true;
                break;
            }
            if (!event.text.empty())
                TextInput::insert(text_, event.text, true);
            else if (auto s = TextInput::edit(text_, event.key, window, true); !s)
                error_ = s.error();
        }
        const int x = ui.width / 2 - 205, y = ui.height / 2 - 68;
        ui.fill({0, 0, ui.width, ui.height}, Palette::background);
        ui.fill({x, y, 410, 151}, Palette::panel);
        ui.text({x + 14, y + 7, 380, 24}, variable(n.op) ? "Variable name" : "Published widget    screen#key",
                Palette::heading);
        TextInput::field(ui, {x + 14, y + 36, 382, 28}, text_, left_, true, {});
        ui.text({x + 14, y + 66, 378, 22}, error_, Palette::warning);
        if (ui.button({x + 215, y + 101, 85, 27}, "Cancel")) {
            editing_ = -1;
            return;
        }
        if (apply || ui.button({x + 310, y + 101, 85, 27}, "Apply")) {
            if (variable(n.op) && (!identifier(text_.text) || text_.text.size() > 48)) {
                error_ = "Use up to 48 letters, digits and underscores";
                return;
            }
            if (!variable(n.op) && !WidgetAddress::parse(text_.text)) {
                error_ = "Use screen#widget with A-Z a-z 0-9 -_.:/ (max 128 bytes)";
                return;
            }
            if (!destinationFree(doc.value, n.op, text_.text, &n)) {
                error_ = "This variable already has a Set var node";
                return;
            }
            if (n.field != text_.text) {
                doc.checkpoint();
                n.field = text_.text;
                if (variable(n.op))
                    for (auto& other : doc.value.nodes)
                        if (variable(other.op) && other.field == n.field && &other != &n) {
                            n.kind = other.kind;
                            break;
                        }
            }
            editing_ = -1;
        }
    }
    void draw(Surface& ui, StudioDocument<Graph>& doc, const Bindings& fields, int index, Box area, int& first) {
        auto& n = doc.value.nodes[index];
        int x = area.x + 8, y = area.y + 72, w = area.w - 16;
        auto note = [&](std::string_view s) {
            ui.text({x, y, w, 22}, s, Palette::secondary);
            y += 24;
        };
        if (n.op == Boolean) {
            if (ui.button({x, y, w, 25}, n.number ? "True" : "False", n.number != 0)) {
                doc.checkpoint();
                n.number = !n.number;
            }
        }
        if (n.op == Variable || n.op == Store || n.op == Visible || n.op == Progress) {
            if (ui.button({x, y, w, 25}, n.field.empty() ? "Set screen#widget" : n.field)) edit(n, index);
            y += 32;
            if (variable(n.op)) {
                if (ui.button({x, y, w, 25}, std::string("Type   ") + typeName(n.kind) + "   >")) {
                    doc.checkpoint();
                    auto next = Kind((int(n.kind) + 1) % 3);
                    for (auto& other : doc.value.nodes)
                        if (variable(other.op) && other.field == n.field) other.kind = next;
                }
                y += 31;
                note("Shared in this system, starts at 0.");
                std::set<std::string> names;
                for (const auto& other : doc.value.nodes)
                    if (variable(other.op) && names.insert(other.field).second) {
                        if (y + 26 > area.y + area.h) break;
                        if (ui.button({x, y, w, 24}, other.field + "   " + typeName(other.kind),
                                      n.field == other.field, destinationFree(doc.value, n.op, other.field, &n)) &&
                            n.field != other.field) {
                            doc.checkpoint();
                            n.field = other.field;
                            n.kind = other.kind;
                        }
                        y += 26;
                    }
            } else
                note("Published UI address, e.g. Hud#hp");
        }
        if (n.op == ReturnValue) note("Exports a float subgraph on save.");
        if (n.op == Velocity2D || n.op == Velocity3D) note("Sets rigid body velocity.");
        if (n.op == Sound) note("Retriggers the actor's AudioSource.");
        if (n.op == Animate) note("Plays this clip on the Animator.");
        if (!external(n.op)) return;
        if (ui.button({x, y, w, 24}, "Refresh functions")) {
            catalog = Catalog::scan(doc.root / "src", doc.storage().read);
            first = 0;
        }
        y += 29;
        int invalid = 0;
        invalidWires(doc, fields, index, [&](int) { ++invalid; });
        if (invalid) {
            if (ui.button({x, y, w, 24}, "Disconnect invalid wires (" + std::to_string(invalid) + ")")) {
                doc.checkpoint();
                invalidWires(doc, fields, index, [](int& link) { link = -1; });
            }
            y += 29;
        }
        if (auto* sig = catalog.find(n.op, n.field)) {
            note(sig->file);
            note(n.field + "   " + sig->describe());
            if (!allowedCall(*sig, doc.value.library())) note(libraryCallError);
            if (n.op == Script)
                note(catalog.find(Native, n.field) ? "C++ candidate on Lua-off builds"
                                                   : "Requires Lua or C++ fallback");
        } else
            note(n.op == Subgraph ? "Save an Argument > Return graph" : "Mark exports with @graph in src/graphs");
        int total = 0;
        for (const auto& [k, s] : catalog.functions)
            total += k.first == n.op;
        int rows = std::max(0, (area.y + area.h - y) / 26);
        first = std::clamp(first + ui.scroll(area), 0, std::max(0, total - rows));
        int row = -first;
        for (const auto& [k, s] : catalog.functions) {
            if (k.first != n.op) continue;
            if (row >= rows) break;
            if (row >= 0 &&
                ui.button({x, y + 26 * row, w, 24}, k.second + (s.ambiguous ? "  (duplicate)" : "  " + s.describe()),
                          n.field == k.second, allowedCall(s, doc.value.library())) &&
                n.field != k.second) {
                doc.checkpoint();
                n.field = k.second;
            }
            ++row;
        }
    }
};
} // namespace Editor::Behavior
