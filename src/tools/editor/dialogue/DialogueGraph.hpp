#pragma once
#include "EditorProject.hpp"

#include <Alpha/Engine/Authoring/DialogueGraphData.hpp>
#include "DialogueGraphLayout.hpp"
#include "DialogueNodeInsert.hpp"
#include "DialogueNodeMoves.hpp"
#include "GraphInteraction.hpp"
#include "GraphMenu.hpp"
#include "ScriptInspector.hpp"
#include "vcs/AccessHint.hpp"
#include <cmath>

namespace Editor {
using Alpha::Engine::Authoring::DialogueGraphData;
class DialogueGraph {
    using Data = DialogueGraphData;
    static auto changes(ScriptInspector& inspector) {
        return Authoring::TextEdit{inspector.document().text, [&](auto begin, auto end, auto&& bytes) {
            inspector.splice(begin, end, std::forward<decltype(bytes)>(bytes));
        }};
    }
    using Position = DialogueGraphLayout::Position;
    DialogueGraphLayout saved_;
    bool layoutIssue_{};
    DialogueNodeMoves moves_;
    GraphSelection selection_;
    GraphDrag move_, link_;
    struct Pin {
        int node{-1}, option{-1};
        bool alternate{};
        bool operator==(const Pin&) const = default;
    };
    enum class Focus { Inspector, Title, Canvas };
    enum class Action { None, Add, Insert, Reply, RemoveReply, Delete, Focus, Fit, Auto, Destination, EditReply, Link, Unlink, Cancel, Checkout };
    GraphMenu<Action> menu_;
    std::filesystem::path checkout_, openTab_;
    bool editable_{true};
    Pin menuPin_;
    bool fromOutput_{};
    std::optional<DialogueNodeInsert> insert_;
    Position insertPosition_;
    struct PendingInsert {
        unsigned revision{};
        std::optional<Position> position;
    } pendingInsert_;
    Focus focus_{};
    bool afterDelete_{}, fitRequested_{}, focusRequested_{}, autoRequested_{}, panned_{};
    int pageStep_{};
    std::uint8_t panButton_{};
    Data graph_;
    std::filesystem::path path_;
    unsigned revision_{};
    std::vector<Position> positions_;
    std::vector<int> visible_;
    std::vector<bool> shown_;
    int selected_{}, page_{};
    Pin pin_;
    Position pan_, grab_;
    float zoom_{1};
    bool recenter_{}, focusOnClick_{};
    std::string_view hoverText_;
    static constexpr int width = 248, row = 23;
    static constexpr unsigned line = Palette::heading, alternate = Palette::warning, invalid = Palette::error;

    static int height(const Data::Node& n) { return 42 + row * int(n.lines.size() + n.outputs.size()); }
    void cancelConnection() {
        pin_ = {};
        fromOutput_ = false;
        link_.cancel();
    }
    void cancelGesture() {
        cancelConnection();
        moves_.cancel(positions_);
        move_.cancel();
        selection_.cancel();
        panButton_ = 0;
    }
    static std::string shorten(std::string_view input, int max) {
        if (max < 2) return {};
        int letters{};
        std::size_t n{};
        while (n < input.size() && letters < max && input[n] != '\n') {
            ++n;
            while (n < input.size() && (static_cast<unsigned char>(input[n]) & 192) == 128)
                ++n;
            ++letters;
        }
        return std::string(input.substr(0, n)) + (n < input.size() ? "…" : "");
    }
    void layout(int w, int h, bool reset) {
        visible_.clear();
        shown_.assign(graph_.nodes.size(), false);
        positions_.resize(graph_.nodes.size());
        int root = graph_.roots[page_];
        visible_.push_back(root);
        shown_[root] = true;
        float bottom{};
        for (unsigned first = 0, depth = 0; first < visible_.size(); ++depth) {
            auto end = unsigned(visible_.size());
            float y = 0;
            for (unsigned j = first; j < end; ++j) {
                int i = visible_[j];
                auto& n = graph_.nodes[i];
                if (reset || (positions_[i].x == 0 && positions_[i].y == 0))
                    positions_[i] = {float(depth * (width + 66)), y};
                y += height(n) + 28;
                for (auto& output : n.outputs) {
                    for (const auto* target : {&output.target, &output.alternate}) {
                        auto found = graph_.ids.find(*target);
                        if (found == graph_.ids.end() || shown_[found->second]) continue;
                        shown_[found->second] = true;
                        visible_.push_back(found->second);
                    }
                }
            }
            bottom = std::max(bottom, y - 28);
            first = end;
        }
        if (reset) {
            positions_[root].y = (bottom - height(graph_.nodes[root])) * .5f;
            for (int i : visible_)
                saved_.apply(graph_.nodes[i].name.text, positions_[i]);
            fit(w, h, .68f);
            if (!shown_[selected_]) selected_ = root;
        }
    }
    void fit(int w, int h, float minimum) {
        auto low = positions_[visible_.front()], high = low;
        for (int i : visible_) {
            low.x = std::min(low.x, positions_[i].x);
            low.y = std::min(low.y, positions_[i].y);
            high.x = std::max(high.x, positions_[i].x + width);
            high.y = std::max(high.y, positions_[i].y + height(graph_.nodes[i]));
        }
        auto wide = high.x - low.x, tall = high.y - low.y;
        zoom_ = std::clamp(std::min((w - 32) / wide, (h - 30) / tall), minimum, 1.1f);
        pan_ = {std::max(16.f, (w - wide * zoom_) / 2) - low.x * zoom_,
                std::max(15.f, (h - tall * zoom_) / 2) - low.y * zoom_};
    }
    void refresh(ScriptInspector& editor, int w, int h) {
        const auto& doc = editor.document();
        const bool writable = editor.editable();
        if (writable != editable_) {
            editable_ = writable;
            closeMenu();
            cancelGesture();
            autoRequested_ = false;
        }
        bool changed = path_ != doc.path;
        // Undo can restore the displayed revision before the next draw.
        const auto pending = std::exchange(pendingInsert_, {});
        if (!changed && revision_ == doc.history().head()) return;
        closeMenu();
        cancelGesture();
        if (changed) {
            blur();
            afterDelete_ = false;
            page_ = selected_ = 0;
            path_ = doc.path;
            positions_.clear();
            moves_ = {};
            layoutIssue_ = !saved_.open(Editor::project.build / "dialogue-layout", path_);
        }
        revision_ = doc.history().head();
        auto previous = std::move(graph_);
        auto profile = DialogueProfile::load(path_, editor.document().storage().read);
        if (!profile) {
            graph_.error = profile.error();
            return;
        }
        if (!graph_.load(doc.text, std::move(*profile))) return;
        page_ = std::min(page_, int(graph_.roots.size()) - 1);
        const bool inserted = !changed && pending.revision == revision_ &&
                              graph_.nodes.size() == previous.nodes.size() + 1;
        if (inserted) {
            selected_ = int(graph_.nodes.size()) - 1;
            recenter_ = true;
        }
        selected_ = std::min(selected_, int(graph_.nodes.size()) - 1);
        if (recenter_) {
            auto root = std::ranges::find(graph_.roots, selected_);
            if (root != graph_.roots.end()) page_ = int(root - graph_.roots.begin());
        }
        auto sameNode = [](const Data::Node& a, const Data::Node& b) {
            return a.name.text == b.name.text && a.entry == b.entry && a.lines.size() == b.lines.size() &&
                   std::ranges::equal(a.outputs, b.outputs, [](const auto& x, const auto& y) {
                       return x.target == y.target && x.alternate == y.alternate;
                   });
        };
        bool rearrange = changed || recenter_ || !std::ranges::equal(previous.nodes, graph_.nodes, sameNode);
        const bool placed = inserted && pending.position.has_value();
        layout(w, h, rearrange && !placed);
        if (placed) positions_[selected_] = *pending.position;
        if (std::exchange(afterDelete_, false)) {
            selected_ = graph_.roots[page_];
            select(editor, selected_, graph_.nodes[selected_].name);
        } else if (recenter_ && shown_[selected_]) {
            const auto& n = graph_.nodes[selected_];
            if (!n.lines.empty()) select(editor, selected_, n.lines.front());
        }
        if (rearrange) selection_.only(selected_);
        recenter_ = false;
    }
    int px(int i, int offset) const { return int(pan_.x + (positions_[i].x + offset) * zoom_); }
    int py(int i, int offset) const { return int(pan_.y + (positions_[i].y + offset) * zoom_); }
    Box bounds(int i) const {
        return {px(i, 0), py(i, 0), int(width * zoom_), int(height(graph_.nodes[i]) * zoom_)};
    }
    int outputY(int i, int k) const {
        return py(i, 38 + (int(graph_.nodes[i].lines.size()) + k) * row + row / 2);
    }
    static bool wire(Surface& ui, int x, int y, int u, int v, unsigned color) {
        bool hit{};
        auto stroke = [&](Box box) { hit |= graphStroke(ui, box, color); };
        int mid = x + (u - x) / 2;
        if (u < x + 10) {
            int top = std::min(y, v) - 27;
            stroke({x, y, 13, 2});
            stroke({x + 12, top, 2, y - top + 2});
            stroke({u - 13, top, x - u + 26, 2});
            stroke({u - 13, top, 2, v - top + 2});
            stroke({u - 13, v, 13, 2});
        } else {
            stroke({x, y, mid - x + 1, 2});
            stroke({mid, std::min(y, v), 2, std::abs(v - y) + 2});
            stroke({mid, v, u - mid, 2});
        }
        return hit;
    }
    Pin edges(Surface& ui) const {
        Pin hit;
        for (int i : visible_) {
            auto& node = graph_.nodes[i];
            for (int k = 0; k < int(node.outputs.size()); ++k) {
                auto& option = node.outputs[k];
                for (bool alt : {false, true}) {
                    auto target = graph_.ids.find(alt ? option.alternate : option.target);
                    if (target == graph_.ids.end()) continue;
                    int j = target->second;
                    int y = outputY(i, k) + (alt ? 6 : 0);
                    int x = px(i, width), u = px(j, 0), v = py(j, 14);
                    if (std::max(x, u) < -16 || std::min(x, u) > ui.width + 16 || std::max(y, v) < 0 ||
                        std::min(y, v) > ui.height + 30)
                        continue;
                    const Pin current{i, k, alt};
                    if (pin_ == current && link_.moved()) continue;
                    if (wire(ui, x, y, u, v, alt ? alternate : line)) hit = current;
                }
            }
        }
        if (pin_.node >= 0 && shown_[pin_.node] && ui.mouse.inside)
            wire(ui, px(pin_.node, width), outputY(pin_.node, pin_.option) + (pin_.alternate ? 6 : 0),
                 int(ui.mouse.x), int(ui.mouse.y),
                 pin_.alternate ? alternate : line);
        return hit;
    }
    void select(ScriptInspector& editor, int i, const Data::Label& label) {
        selected_ = i;
        if (label.range.end)
            editor.selectText(label.range.begin, label.range.end, &label != &graph_.nodes[i].name);
    }
    void selectTitle(ScriptInspector& editor, int index) {
        selection_.only(index);
        select(editor, index, graph_.nodes[index].name);
        focus_ = Focus::Title;
    }
    void eraseSelected(ScriptInspector& editor) {
        if (!editor.editable()) return;
        auto reason = graph_.removalBlock(selected_);
        if (!reason.empty()) {
            editor.info = reason;
            return;
        }
        if (!graph_.removeNode(changes(editor), selected_)) {
            editor.info = "Cannot remove dialogue node";
            return;
        }
        focus_ = Focus::Canvas;
        afterDelete_ = true;
        recenter_ = false;
        cancelGesture();
        editor.info = "Node and incoming links removed    Ctrl + Z   Undo";
    }
    void connect(ScriptInspector& editor, std::string_view target, bool terminal = false) {
        const auto pin = pin_;
        cancelConnection();
        if (!editor.editable() || pin.node < 0) return;
        const auto& output = graph_.nodes[pin.node].outputs[pin.option];
        if (!terminal && target.empty() && !pin.alternate && !output.automatic) {
            editor.info = "A reply needs a destination or action. Link unchanged.";
            return;
        }
        if (!terminal && target == (pin.alternate ? output.alternate : output.target)) return;
        graph_.connect(changes(editor), output, target, pin.alternate, terminal);
        recenter_ = true;
    }
    Box input(int i) const { return {px(i, 0) - 6, py(i, 14) - 6, 13, 13}; }
    int cardAt(float x, float y) const {
        for (auto it = visible_.rbegin(); it != visible_.rend(); ++it)
            if (bounds(*it).contains(x, y) || input(*it).contains(x, y)) return *it;
        return -1;
    }
    Box socket(int i, int k, bool alt) const {
        const auto b = bounds(i);
        const auto y = outputY(i, k);
        if (!graph_.nodes[i].outputs[k].action.empty())
            return {b.x + b.w - 71, y - 10, 66, 20};
        return {b.x + b.w - (alt ? 38 : 19), y - 9, 18, 18};
    }
    Pin outputAt(int i, float x, float y) const {
        if (zoom_ < .55f) return {};
        const auto& outputs = graph_.nodes[i].outputs;
        for (int k = 0; k < int(outputs.size()); ++k) {
            const auto& out = outputs[k];
            if (socket(i, k, false).contains(x, y)) return {i, k};
            if (out.action.empty() && !out.automatic && !out.target.empty() &&
                socket(i, k, true).contains(x, y)) return {i, k, true};
        }
        return {};
    }
    Pin incoming(int i) const {
        Pin result;
        const auto& name = graph_.nodes[i].name.text;
        for (int source : visible_) {
            const auto& outputs = graph_.nodes[source].outputs;
            for (int k = 0; k < int(outputs.size()); ++k) {
                for (bool alt : {false, true}) {
                    if ((alt ? outputs[k].alternate : outputs[k].target) != name) continue;
                    if (result.node >= 0) return {}; // An ambiguous input must not detach a random answer.
                    result = {source, k, alt};
                }
            }
        }
        return result;
    }
    void beginLink(Surface& ui, Pin pin, bool fromOutput) {
        focus_ = Focus::Canvas;
        selected_ = pin.node;
        selection_.only(selected_);
        pin_ = pin;
        fromOutput_ = fromOutput;
        link_.begin(ui);
    }
    void offerInsert(ScriptInspector& editor, const Surface& ui, const PointerState& drop) {
        menuPin_ = pin_;
        cancelConnection();
        if (!editor.editable()) return;
        const auto& output = graph_.nodes[menuPin_.node].outputs[menuPin_.option];
        insert_ = DialogueNodeInsert::prepare(graph_, editor.document().text, menuPin_.node,
                                               output, menuPin_.alternate);
        if (!insert_) {
            editor.info = "Cannot create a dialogue node. Check the output and file size.";
            return;
        }
        insertPosition_ = {(drop.x - pan_.x) / zoom_, (drop.y - pan_.y) / zoom_ - 14.f};
        const auto& route = menuPin_.alternate ? output.alternate : output.target;
        menu_.open(ui, drop);
        menu_.add(graph_.ids.contains(route) ? "Insert dialogue node" : "New dialogue node", Action::Insert);
        if ((menuPin_.alternate || output.automatic) && !route.empty()) menu_.add("Disconnect", Action::Unlink);
    }
    void insertNode(ScriptInspector& editor, DialogueNodeInsert plan) {
        editor.commit(std::move(plan.change), "Insert dialogue node");
        if (editor.document().history().head() == revision_) return;
        pendingInsert_ = {editor.document().history().head(), insertPosition_};
        saved_.set(plan.name, insertPosition_);
        layoutIssue_ = !saved_.save();
    }
    void updateLink(ScriptInspector& editor, const Surface& ui, Pin edge) {
        switch (link_.update(ui)) {
        case GraphDrop::Click: // Keep the two-click workflow, including destinations on another page.
            link_.cancel();
            return;
        case GraphDrop::Cancel: return cancelConnection();
        case GraphDrop::None: return;
        case GraphDrop::Release: break;
        }
        const auto m = GraphDrag::pointer(ui);
        const int i = cardAt(m.x, m.y);
        if (i < 0) {
            if (edge.node >= 0) return cancelConnection();
            if (fromOutput_) return offerInsert(editor, ui, m);
            return connect(editor, {});
        }
        if (outputAt(i, m.x, m.y).node >= 0 || (i == pin_.node && !input(i).contains(m.x, m.y)))
            return cancelConnection();
        connect(editor, graph_.nodes[i].name.text);
    }
    void updateMove(const Surface& ui) {
        const auto drop = move_.update(ui);
        if (drop == GraphDrop::Click && focusOnClick_) focusRequested_ = true;
        if (drop == GraphDrop::Cancel || drop == GraphDrop::Click) return moves_.cancel(positions_);
        if (!move_.moved()) return;
        const auto m = GraphDrag::pointer(ui);
        moves_.preview(positions_, (m.x - grab_.x) / zoom_, (m.y - grab_.y) / zoom_);
        if (drop == GraphDrop::Release && moves_.commit(revision_, graph_.nodes, positions_, saved_))
            layoutIssue_ = !saved_.save();
    }
    // Return the single card whose text can receive this press.
    int press(Surface& ui, ScriptInspector& editor, Pin edge) {
        const auto& m = ui.mouse;
        const int i = cardAt(m.x, m.y);
        if (pin_.node >= 0) {
            if (i >= 0) connect(editor, graph_.nodes[i].name.text);
            else cancelConnection();
            return -1;
        }
        if (editable_) {
            const bool output = i >= 0 && !input(i).contains(m.x, m.y);
            const auto source = i < 0 ? edge : output ? outputAt(i, m.x, m.y) : incoming(i);
            if (source.node >= 0) {
                beginLink(ui, source, output);
                return -1;
            }
        }
        focus_ = Focus::Canvas;
        if (i < 0) {
            selection_.begin(ui);
            return -1;
        }
        if (!selection_.pick(i, ui)) {
            selected_ = selection_.primary(selected_);
            return -1;
        }
        selected_ = i;
        if (zoom_ < .55f || m.y < py(i, 28)) {
            select(editor, i, graph_.nodes[i].name);
            focus_ = Focus::Title;
            focusOnClick_ = zoom_ < .55f && !ui.gestures.control && !ui.gestures.shift;
            if (editable_) {
                move_.begin(ui);
                grab_ = {m.x, m.y};
                moves_.begin(selection_.ids(), graph_.nodes, positions_, saved_);
            } else if (focusOnClick_) focusRequested_ = true;
            return -1;
        }
        return i;
    }
    void card(Surface& ui, ScriptInspector& editor, int i, bool pressed, bool target) {
        auto box = bounds(i);
        if (box.x + box.w < 0 || box.x > ui.width || box.y + box.h < 0 || box.y > ui.height) return;
        auto& n = graph_.nodes[i];
        ui.fill(box, Palette::panel);
        Box title{box.x, box.y, box.w, int(28 * zoom_)};
        ui.fill(title, n.entry ? Palette::graphEntry : Palette::section);
        ui.text({box.x + 11, box.y, box.w - 18, title.h}, shorten(n.name.text, (box.w - 22) / 8), Palette::text);
        ui.outline(box, target ? Palette::success : selection_.contains(i) ? Palette::focus : Palette::divider);
        ui.fill({box.x - 4, py(i, 14) - 4, 9, 9}, n.entry ? Palette::success : line);
        if (ui.hover(title)) hoverText_ = n.name.text;
        if (zoom_ < .55f) return;
        int offset = 32;
        auto label = [&](const Data::Label& value, int reserve, unsigned color) {
            Box area{box.x + 4, py(i, offset), box.w - reserve, int(row * zoom_)};
            if (ui.hover(area)) {
                ui.fill(area, Palette::hover);
                hoverText_ = value.text;
            }
            ui.text({area.x + 7, area.y, area.w - 9, area.h}, shorten(value.text, (area.w - 15) / 8), color);
            if (pressed && ui.click(area)) {
                select(editor, i, value);
                blur();
            }
            offset += row;
        };
        for (auto& sentence : n.lines)
            label(sentence, 8, Palette::text);
        ui.fill({box.x + 5, py(i, offset + 2), box.w - 10, 1}, Palette::divider);
        offset += 6;
        for (int k = 0; k < int(n.outputs.size()); ++k) {
            const auto& output = n.outputs[k];
            const auto& caption = output.action;
            label(output.label, caption.empty() ? 43 : 76, Palette::secondary);
            if (!caption.empty()) {
                Box action = socket(i, k, false);
                if (ui.hover(action)) ui.fill(action, Palette::hover);
                ui.text(action, shorten(caption, 9), Palette::warning, true);
            } else {
                for (bool alt : {false, true}) {
                    if (alt && (output.automatic || output.target.empty())) continue;
                    Pin pin{i, k, alt};
                    Box hit = socket(i, k, alt);
                    const auto& id = alt ? output.alternate : output.target;
                    auto color = !id.empty() && !graph_.ids.contains(id) ? invalid : alt ? alternate : line;
                    if (ui.hover(hit) || pin_ == pin) ui.fill(hit, Palette::hover);
                    Box port{hit.x + 4, hit.y + 4, 10, 10};
                    if (id.empty())
                        ui.outline(port, color);
                    else
                        ui.fill(port, color);
                }
            }
        }
    }

    void add(ScriptInspector& editor, bool reply) {
        if (!editor.editable()) return;
        if (!graph_.addNode(changes(editor), selected_, reply)) {
            editor.info = "Dialogue exceeds 2 MiB";
            return;
        }
        pendingInsert_ = {editor.document().history().head(), {}};
    }
    void openMenu(ScriptInspector& editor, Surface& ui, Pin hit) {
        insert_.reset();
        // Cards are painted over wires, with the last visible card on top.
        for (auto it = visible_.rbegin(); it != visible_.rend(); ++it) {
            auto b = bounds(*it);
            if (!ui.hover(b)) continue;
            hit = {*it};
            if (zoom_ >= .55f) {
                const auto& outputs = graph_.nodes[*it].outputs;
                for (int k = 0; k < int(outputs.size()); ++k) {
                    int y = outputY(*it, k);
                    if (!ui.hover({b.x, y-9, b.w, 18})) continue;
                    hit.option = k;
                    hit.alternate = !outputs[k].automatic && !outputs[k].target.empty() &&
                                    ui.hover({b.x + b.w - 38, y - 9, 18, 18});
                    break;
                }
            }
            break;
        }
        menuPin_ = hit;
        menu_.open(ui);
        const auto access = editor.document().storage().access(path_);
        if (!editable_ || access.localSave)
            menu_.add(Vcs::AccessHint::checkoutLabel(access), Action::Checkout, Vcs::AccessHint::canCheckout(access));
        if (pin_.node >= 0) menu_.add("Cancel connection", Action::Cancel, true, "Esc");
        if (hit.node >= 0) {
            selectTitle(editor, hit.node);
            const auto& node = graph_.nodes[hit.node];
            if (hit.option >= 0) {
                const auto& out = node.outputs[hit.option];
                const auto& target = hit.alternate ? out.alternate : out.target;
                if (auto to = graph_.ids.find(target); to != graph_.ids.end())
                    menu_.add("Go to destination", Action::Destination, true, {}, to->second);
                if (!out.automatic) menu_.add("Select reply text", Action::EditReply);
                menu_.add(hit.alternate ? "Connect alternate" : "Connect to node", Action::Link, editable_);
                if (hit.alternate || out.automatic)
                    menu_.add("Disconnect", Action::Unlink, editable_ && !target.empty());
            } else {
                menu_.add("Focus node", Action::Focus, true, "F");
                menu_.add("Add reply", Action::Reply, editable_ && graph_.canReply(node));
                menu_.add("Remove last reply", Action::RemoveReply, editable_ && graph_.canRemoveChoice(node));
                menu_.add("Delete node", Action::Delete, editable_ && graph_.removalBlock(hit.node).empty(), "Del");
            }
        } else {
            focus_ = Focus::Canvas;
            menu_.add("Add node", Action::Add, editable_);
            menu_.add("Auto layout", Action::Auto, editable_);
        }
        menu_.add("Fit graph", Action::Fit, true, "Home");
    }

  public:
    bool menuActive() const { return menu_.active(); }
    auto takeCheckout() { return std::exchange(checkout_, {}); }
    auto takeOpenTab() { return std::exchange(openTab_, {}); }
    void closeMenu() { menu_.close(); insert_.reset(); }
    void drawMenu(ScriptInspector& editor, Surface& ui, const Window* window) {
        if (!editing(editor) || path_ != editor.document().path || revision_ != editor.document().history().head() ||
            editable_ != editor.editable()) {
            closeMenu();
            return;
        }
        auto [action, index] = menu_.draw(ui, window);
        if (action == Action::None) {
            if (!menu_.active()) insert_.reset();
            return;
        }
        auto insert = std::exchange(insert_, {});
        cancelGesture();
        focus_ = Focus::Canvas;
        switch (action) {
        case Action::Checkout: {
            // A background checkout can start or finish while this menu is open.
            const auto access = editor.document().storage().access(path_);
            if ((!editable_ || access.localSave) && Vcs::AccessHint::canCheckout(access)) checkout_ = path_;
            break;
        }
        case Action::Fit: fitRequested_ = true; break;
        case Action::Auto: autoRequested_ = true; break;
        case Action::Destination: selectTitle(editor, index); focusRequested_ = true; break;
        case Action::EditReply:
            select(editor, menuPin_.node, graph_.nodes[menuPin_.node].outputs[menuPin_.option].label);
            blur();
            break;
        case Action::Focus: focusRequested_ = true; break;
        case Action::Insert: if (insert) insertNode(editor, std::move(*insert)); break;
        case Action::Add: case Action::Reply: add(editor, action == Action::Reply); break;
        case Action::Delete: eraseSelected(editor); break;
        case Action::RemoveReply:
            graph_.removeChoice(changes(editor), graph_.nodes[selected_]);
            recenter_ = true;
            break;
        case Action::Link: pin_ = menuPin_; break;
        case Action::Unlink: pin_ = menuPin_; connect(editor, ""); break;
        default: break;
        }
    }
    void blur() { focus_ = Focus::Inspector; }
    bool handle(ScriptInspector& editor, const TextInput::Input& event) {
        const auto& key = event.key;
        if (key.scancode == Alpha::Engine::Key::Escape && menu_.active()) {
            closeMenu();
            return true;
        }
        const bool busy = pin_.node >= 0 || selection_.active() || move_.active() || panButton_;
        if (key.scancode == Alpha::Engine::Key::Escape && busy) {
            cancelGesture();
            return true;
        }
        if (focus_ == Focus::Inspector) return false;
        if (move_.active() || selection_.active() || link_.active() || panButton_) return true;
        if ((key.mod & Alpha::Engine::KeyModifier::Control) &&
            (key.scancode == Alpha::Engine::Key::Z || key.scancode == Alpha::Engine::Key::Y)) {
            const bool redo = key.scancode == Alpha::Engine::Key::Y || (key.mod & Alpha::Engine::KeyModifier::Shift);
            if (!editor.editable() || path_ != editor.document().path || !graph_.error.empty() ||
                revision_ != editor.document().history().head() ||
                !moves_.restore(redo, revision_, graph_.nodes, positions_, saved_)) return false;
            layoutIssue_ = !saved_.save();
            return true;
        }
        if (key.mod & (Alpha::Engine::KeyModifier::Control | Alpha::Engine::KeyModifier::Alt | Alpha::Engine::KeyModifier::Super)) {
            blur();
            return false;
        }
        if (!event.text.empty()) return true;
        if (!graph_.error.empty() || path_ != editor.document().path ||
            revision_ != editor.document().history().head())
            return true;
        switch (key.scancode) {
        case Alpha::Engine::Key::PageUp:
            pageStep_ = -1;
            return true;
        case Alpha::Engine::Key::PageDown:
            pageStep_ = 1;
            return true;
        case Alpha::Engine::Key::Home:
            fitRequested_ = true;
            return true;
        case Alpha::Engine::Key::F:
            focusRequested_ = true;
            return true;
        case Alpha::Engine::Key::Escape:
            editor.hide();
            return true;
        case Alpha::Engine::Key::Left:
        case Alpha::Engine::Key::Up:
        case Alpha::Engine::Key::Right:
        case Alpha::Engine::Key::Down: {
            auto it = std::ranges::find(visible_, selected_);
            if (it == visible_.end()) return true;
            int step = key.scancode == Alpha::Engine::Key::Left || key.scancode == Alpha::Engine::Key::Up ? -1 : 1;
            int next = std::clamp(int(it - visible_.begin()) + step, 0, int(visible_.size()) - 1);
            selectTitle(editor, visible_[next]);
            focusRequested_ = true;
            return true;
        }
        case Alpha::Engine::Key::Delete:
            break;
        default:
            return true;
        }
        if (focus_ == Focus::Title && selection_.ids().size() == 1 && !key.repeat &&
            !(key.mod & (Alpha::Engine::KeyModifier::Control | Alpha::Engine::KeyModifier::Shift | Alpha::Engine::KeyModifier::Alt | Alpha::Engine::KeyModifier::Super)) &&
            path_ == editor.document().path && revision_ == editor.document().history().head() &&
            graph_.error.empty())
            eraseSelected(editor);
        return true;
    }
    static Status check(const std::filesystem::path& root, Surface& ui) {
        DialogueGraphLayout saved, restored;
        DialogueGraphLayout::Position position;
        if (!saved.open(root / "positions", "test.json")) return fail("Cannot initialize graph positions");
        saved.set("Node 1", {-22.5f, 310});
        if (!saved.save() || !restored.open(root / "positions", "test.json") ||
            !restored.apply("Node 1", position) || position.x != -22.5f || position.y != 310)
            return fail("Dialogue position not restored");
        restored.reset("Node 1");
        if (!restored.save() || !saved.open(root / "positions", "test.json") ||
            saved.apply("Node 1", position))
            return fail("Dialogue position reset failed");
        auto dir = root / "assets" / "dialogues";
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        if (ec) return fail(ec.message());
        auto put = [&](const std::filesystem::path& path, std::string_view source) {
            return writeDocumentFile(path, std::string(source));
        };
        if (!put(
                dir.parent_path() / "dialogue.json",
                R"({"entry":"a","locales":[{"name":"en","path":"dialogues/en.json"},{"name":"ru","path":"dialogues/ru.json"}],
                    "profiles":[{"locales":["dialogues/test.en.json","dialogues/test.ru.json"],
                    "requireEntry":true,"sentences":1,"minReplies":1,"maxReplies":3,"actions":["end","leave"]}]})"))
            return fail("Cannot create dialogue manifest");
        std::string source = R"({"characters":[{"id":"p","name":"P"}],"nodes":[
            {"id":"a","characterId":"p","sentences":["Hello"],"nextId":"b","options":[]},
            {"id":"b","characterId":"p","sentences":["Done"],"nextId":null,"options":[]}]})";
        if (!put(dir / "en.json", source)) return fail("Cannot create dialogue");
        auto translation = source;
        translation.replace(translation.find("Hello"), 5, "Привет");
        if (!put(dir / "ru.json", translation)) return fail("Cannot create second dialogue");
        ScriptInspector edit;
        edit.browse(dir / "ru.json");
        auto greeting = translation.find("Привет");
        edit.splice(greeting, greeting + std::string_view("Привет").size(), "Привет, друг");
        edit.browse(dir / "en.json");
        Data data;
        auto rules = DialogueProfile::load(edit.document().path);
        if (!rules) return fail(rules.error());
        auto reload = [&] { return data.load(edit.document().text, *rules) && !data.broken; };
        if (!reload() || data.nodes.size() != 2 || data.roots.size() != 1)
            return fail("Invalid dialogue graph");
        {
            DialogueGraph view;
            view.refresh(edit, 720, 480);
            for (bool reply : {false, true}) {
                view.add(edit, reply);
                if (view.selected_ != 0 || edit.document().text == source)
                    return fail("Selected a dialogue node before the graph was refreshed");
                edit.undo(false);
                view.refresh(edit, 720, 480);
                if (view.selected_ != 0 || view.pendingInsert_.revision || edit.document().text != source)
                    return fail("Early Undo left a pending dialogue selection");
                view.add(edit, reply);
                view.refresh(edit, 720, 480);
                if (view.selected_ != 2 || !view.selection_.contains(2))
                    return fail("New dialogue node was not selected after refresh");
                edit.undo(false);
                view.refresh(edit, 720, 480);
                view.selectTitle(edit, 0);
            }
        }
        {
            const auto& out = data.nodes[0].outputs[0];
            if (DialogueNodeInsert::prepare(data, source, 0, out, true))
                return fail("An automatic dialogue link offered an alternate destination");
            auto plan = DialogueNodeInsert::prepare(data, source, 0, out, false);
            if (!plan) return fail("No dialogue node available for a nextId link");
            auto draft = source;
            auto replace = [&](auto pos, auto count, std::string_view bytes) { draft.replace(pos, count, bytes); };
            plan->change.replay(draft, true, replace);
            Data inserted;
            if (!inserted.load(draft) || inserted.broken || inserted.nodes.size() != 3 ||
                inserted.nodes[0].outputs[0].target != plan->name || inserted.nodes.back().outputs[0].target != "b")
                return fail("An inserted dialogue node lost the original nextId");
            plan->change.replay(draft, false, replace);
            if (draft != source) return fail("Undo of a dialogue insertion changed the source");
        }
        data.addNode(changes(edit), 0, true);
        if (!reload() || data.nodes.size() != 3 || data.nodes[0].outputs.front().target != "node_3" ||
            data.nodes[2].outputs.front().target != "b")
            return fail("Cannot add dialogue reply");
        edit.undo(false);
        if (edit.document().text != source) return fail("Dialogue undo failed");
        edit.undo(true);
        edit.save();
        if (edit.pending()) return fail(edit.info);
        auto ru = readDocumentFile(dir / "ru.json");
        if (!ru || !ru->contains("Привет, друг") || !data.load(*ru) || data.nodes.size() != 3 ||
            data.nodes[0].outputs.front().target != "node_3")
            return fail("Dialogue locales not linked");
        if (!reload()) return fail("Missing dialogue after save");
        data.connect(changes(edit), data.nodes[0].outputs.front(), "b", false);
        if (!reload() || data.nodes[0].outputs.front().target != "b" || !data.removalBlock(2).empty())
            return fail("Cannot redirect dialogue answer");
        data.removeNode(changes(edit), 2);
        if (!reload() || data.nodes.size() != 2 || !data.removalBlock(1).empty())
            return fail("Invalid node removal");
        data.removeChoice(changes(edit), data.nodes.front());
        if (!reload() || !data.nodes.front().outputs.front().automatic) return fail("Invalid automatic link");
        data.connect(changes(edit), data.nodes.front().outputs.front(), "b", false);
        if (!reload() || data.nodes.front().outputs.front().target != "b") return fail("Invalid nextId");
        if (data.removeNode(changes(edit), 0) || !data.removeNode(changes(edit), 1) || !reload() || data.nodes.size() != 1 ||
            !data.nodes.front().outputs.front().target.empty() || data.removeNode(changes(edit), 0))
            return fail("Cannot clear automatic links or protect the start node");
        edit.browse(dir / "ru.json");
        if (edit.document().text != *ru || edit.dirty()) return fail("Translation buffer did not synchronize");
        auto at = edit.document().text.find("Done");
        edit.splice(at, at + 4, "Готово");
        if (edit.saveAll() || !edit.modified(dir / "ru.json") || !edit.modified(dir / "en.json") ||
            readDocumentFile(dir / "ru.json") != ru)
            return fail("Deleting an unsaved translation must fail without changing either buffer");
        edit.browse(dir / "en.json");
        edit.undo(false);
        if (!reload() || data.nodes.size() != 2) return fail("Cannot restore draft node");
        edit.browse(dir / "ru.json");
        if (!edit.saveAll() || edit.pending()) return fail(edit.info);
        ru = readDocumentFile(dir / "ru.json");
        if (!ru || !ru->contains("Готово") || !data.load(*ru) || data.nodes.size() != 2 ||
            data.nodes.front().outputs.front().target != "b")
            return fail("Save All did not merge translation and graph edits");
        const auto en = readDocumentFile(dir / "en.json");
        data.connect(changes(edit), data.nodes.front().outputs.front(), "", false);
        edit.browse(dir / "en.json");
        if (!reload()) return fail("Cannot read updated source draft");
        data.connect(changes(edit), data.nodes.front().outputs.front(), "a", false);
        if (edit.saveAll() || !edit.modified(dir / "en.json") || !edit.modified(dir / "ru.json") ||
            readDocumentFile(dir / "en.json") != en || readDocumentFile(dir / "ru.json") != ru)
            return fail("Conflicting dialogue edits overwrote a locale");
        source = R"({"characters":[{"id":"p","name":"P"}],"nodes":[
            {"id":"a","entry":true,"characterId":"p","sentences":["Start"],"options":[
                {"text":"Lost","id":"node_16"},{"text":"Keep","id":"b","alternate":"node_16"},{"text":"Last","action":"leave"}]},
            {"id":"node_16","entry":false,"characterId":"p","sentences":["New line"],"options":[{"text":"Again","id":"node_16"}]},
            {"id":"b","entry":false,"characterId":"p","sentences":["Line"],"options":[
                {"text":"End","action":"end"},{"text":"New answer","id":"node_16"}]}]})";
        if (!data.load(source) || !data.canReply(data.nodes.front()) || !data.canRemoveChoice(data.nodes[1]))
            return fail("Unconfigured dialogues inherited project restrictions");
        {
            const auto& exit = data.nodes.front().outputs.back();
            auto plan = DialogueNodeInsert::prepare(data, source, 0, exit, false);
            if (!plan) return fail("Cannot add a dialogue node before an action");
            auto draft = source;
            plan->change.replay(draft, true, [&](auto pos, auto count, std::string_view bytes) {
                draft.replace(pos, count, bytes);
            });
            Data inserted;
            if (!inserted.load(draft) || inserted.broken || inserted.nodes.size() != 4 ||
                inserted.nodes.front().outputs.back().target != plan->name ||
                inserted.nodes.back().outputs.size() != 1 || inserted.nodes.back().outputs[0].action != "leave")
                return fail("Dialogue insertion lost a terminal action");
        }
        translation = source;
        translation.replace(translation.find("Keep"), 4, "Оставить");
        translation.replace(translation.find("Last"), 4, "Последний");
        translation.replace(translation.find("End"), 3, "Конец");
        if (!put(dir / "test.en.json", source) || !put(dir / "test.ru.json", translation))
            return fail("Cannot create linked dialogue test");
        ScriptInspector linked;
        linked.browse(dir / "test.en.json");
        auto action = source.find("\"leave\"");
        linked.splice(action, action + 7, "\"unknown\"");
        linked.save();
        if (!linked.dirty() || readDocumentFile(dir / "test.en.json") != source ||
            readDocumentFile(dir / "test.ru.json") != translation)
            return fail("Dialogue profile accepted an unsupported action");
        linked.undo(false);
        DialogueGraph view;
        view.refresh(linked, 720, 480);
        if (!view.graph_.error.empty() || view.graph_.removalBlock(0).empty() ||
            view.graph_.canReply(view.graph_.nodes.front()) || view.graph_.canRemoveChoice(view.graph_.nodes[1]))
            return fail("Cannot protect only entry");
        constexpr Box region{80,80,720,536};
        auto frame = [&](int x,int y,bool pressed,bool held, MouseButtonMask button = RightButton) {
            ui.begin(nullptr);
            ui.mouse = {.x=float(x), .y=float(y), .inside=true};
            ui.gestures.pressed = pressed ? button : 0;
            ui.gestures.held = held ? button : 0;
            view.draw(linked,ui,region);
        };
        auto before = view.pan_;
        ui.begin(nullptr);
        ui.mouse = {.x=float(region.x+90), .y=float(region.y+13), .pressed=true, .inside=true};
        view.draw(linked,ui,region);
        if (view.takeOpenTab() != linked.document().path || !view.takeOpenTab().empty())
            return fail("Dialogue tab request did not preserve its source path");
        frame(90,120,true,true);
        frame(110,146,false,true);
        frame(110,146,false,false);
        if (view.menuActive() || view.pan_.x != before.x+20 || view.pan_.y != before.y+26)
            return fail("Dialogue panning opened a context menu or lost the drag");
        frame(110,146,true,true,MiddleButton);
        frame(90,120,false,true,MiddleButton);
        frame(90,120,false,false);
        if (view.menuActive() || std::abs(view.pan_.x-before.x) > .01f || std::abs(view.pan_.y-before.y) > .01f)
            return fail("Dialogue middle-button pan changed the selection or opened a menu");
        auto entry = view.bounds(0);
        int portX = region.x+entry.x+entry.w-10, portY = region.y+30+view.outputY(0,0);
        frame(portX,portY,true,false);
        ui.mouse = {.x=float(portX+12), .y=float(portY+12), .pressed=true, .inside=true};
        ui.gestures = {};
        view.drawMenu(linked,ui,nullptr);
        if (!view.focusRequested_ || view.selected_!=1 || linked.document().text!=source)
            return fail("Dialogue reply menu failed to navigate to its destination");
        frame(0,0,false,false);
        view.fitRequested_ = true;
        frame(0,0,false,false);
        if (!view.saved_.open(root / "positions", "interaction.json"))
            return fail("Cannot initialize the dialogue drag fixture");
        enum class Mouse { Press, Held, Release };
        auto left = [&](int x, int y, Mouse phase, bool control = false) {
            ui.begin(nullptr);
            ui.mouse = {.x=float(region.x+x), .y=float(region.y+30+y), .down=phase != Mouse::Release,
                        .pressed=phase == Mouse::Press, .released=phase == Mouse::Release, .inside=true};
            ui.gestures.control = control;
            view.draw(linked,ui,region);
        };
        auto key = [&](Alpha::Engine::Key code, Alpha::Engine::KeyModifier mod = {}) {
            return view.handle(linked, {{code, mod}, {}});
        };
        using enum Alpha::Engine::KeyModifier;
        const auto start = view.bounds(0);
        const int titleX = start.x + 24, titleY = start.y + 12;
        const auto original = view.positions_;
        const auto initialPan = view.pan_;
        left(6, 6, Mouse::Press);
        left(714, 474, Mouse::Held);
        left(714, 474, Mouse::Release);
        if (view.selection_.ids().size() != 3 || view.pan_.x != initialPan.x || view.pan_.y != initialPan.y)
            return fail("Dialogue marquee missed visible cards or panned the graph");
        auto shifted = [&](float offset) {
            for (auto i : view.visible_)
                if (std::abs((view.positions_[i].x-original[i].x)*view.zoom_-offset) > .01f ||
                    view.positions_[i].y != original[i].y) return false;
            return true;
        };
        left(titleX, titleY, Mouse::Press);
        left(titleX+21, titleY, Mouse::Held);
        if (!shifted(21) || !key(Key::Escape) || !shifted(0)) return fail("Cannot cancel a dialogue group move");
        left(titleX+21, titleY, Mouse::Release);
        left(titleX, titleY, Mouse::Press);
        left(titleX+21, titleY, Mouse::Release);
        if (!shifted(21) || !key(Key::Z, Control) || !shifted(0) || !key(Key::Y, Control) ||
            !shifted(21) || !key(Key::Z, Control) || !shifted(0) || linked.document().text != source)
            return fail("Dialogue group undo or redo modified the wrong document");
        left(titleX, titleY, Mouse::Press, true);
        left(titleX, titleY, Mouse::Release);
        if (view.selection_.contains(0) || view.selection_.ids().size() != 2)
            return fail("Cannot toggle a card in the dialogue selection");
        const int port = start.x + start.w - 10, firstY = view.outputY(0,0), secondY = view.outputY(0,1);
        const auto destination = view.bounds(2);
        const int toX = destination.x + 12, toY = destination.y + 12;
        left(port, firstY, Mouse::Press);
        left(toX, toY, Mouse::Held);
        if (!key(Key::Escape)) return fail("Dialogue connection did not capture Escape");
        left(toX, toY, Mouse::Release);
        left(port, firstY, Mouse::Press);
        left(6, 6, Mouse::Release);
        if (!view.menuActive() || !key(Key::Escape) || view.menuActive() || linked.document().text != source)
            return fail("Cancelling the dialogue creation menu changed the source");
        left(port - 19, secondY, Mouse::Press);
        left(port, firstY, Mouse::Release); // An output is not a destination.
        left(port - 19, secondY, Mouse::Press);
        left(-8, 6, Mouse::Release);
        if (view.menuActive() || view.pin_.node >= 0 || linked.document().text != source)
            return fail("Invalid dialogue drops changed a reply");
        auto restore = [&] {
            frame(0,0,false,false);
            linked.undo(false);
            frame(0,0,false,false);
            return linked.document().text == source;
        };
        left(port + 20, firstY, Mouse::Press); // Grab the actual wire.
        left(toX, toY, Mouse::Release);
        if (!data.load(linked.document().text) || data.nodes[0].outputs[0].target != "b" || !restore())
            return fail("Dialogue wire redirection was not a single edit");
        left(port + 20, secondY + 6, Mouse::Press);
        left(6, 6, Mouse::Release);
        if (!data.load(linked.document().text) || !data.nodes[0].outputs[1].alternate.empty() ||
            data.nodes[0].outputs[1].target != "b" || !restore())
            return fail("Dropping an alternate wire did not preserve the primary reply");
        auto createFrom = [&](int x, int y) {
            left(x, y, Mouse::Press);
            left(150, 50, Mouse::Release);
            if (!view.menuActive() || linked.document().text != source) return false;
            ui.mouse = {.x=float(region.x+150+12), .y=float(region.y+30+50+12), .pressed=true, .inside=true};
            view.drawMenu(linked, ui, nullptr);
            frame(0,0,false,false);
            return !view.menuActive() && data.load(linked.document().text) && !data.broken &&
                   data.nodes.size() == 4 && data.nodes.back().outputs.size() == 1 &&
                   std::abs(view.px(3,0)-150) <= 1 && std::abs(view.py(3,14)-50) <= 1;
        };
        if (!createFrom(port - 19, secondY) || data.nodes[0].outputs[1].target != "b" ||
            data.nodes[0].outputs[1].alternate != data.nodes.back().name.text ||
            data.nodes.back().outputs.front().target != "node_16" || !restore())
            return fail("Dialogue insertion did not preserve both branches and undo together");
        if (!createFrom(port - 19, firstY) || data.nodes[0].outputs[0].target != "node_16" ||
            data.nodes[0].outputs[0].alternate != data.nodes.back().name.text || !restore())
            return fail("Creating a node on a free dialogue port changed another route");
        left(port, firstY, Mouse::Press);
        left(port, firstY, Mouse::Release);
        left(toX, toY, Mouse::Press);
        left(toX, toY, Mouse::Release);
        if (!data.load(linked.document().text) || data.nodes[0].outputs[0].target != "b" || !restore())
            return fail("Two-click dialogue connections stopped working");
        auto remove = [&](int i) {
            auto card = view.bounds(i);
            int x = region.x+card.x+16, y = region.y+30+card.y+9;
            frame(x,y,true,false);
            if (!view.menuActive() || view.selected_!=i) return false;
            ui.mouse = {.x=float(x+12), .y=float(y+3*22+12), .pressed=true, .inside=true};
            ui.gestures = {};
            view.drawMenu(linked,ui,nullptr);
            return !view.menuActive();
        };
        if (!remove(0) || linked.document().text!=source) return fail("Dialogue menu deleted the only entry");
        if (!remove(1) || linked.document().text.contains("node_16")) return fail("Dialogue menu missed its node");
        view.refresh(linked,720,480);
        linked.undo(false);
        if (linked.document().text!=source) return fail("Dialogue menu deletion was not undoable");
        view.refresh(linked,720,480);
        view.blur();
        ui.begin(nullptr);
        TextInput::Input del{};
        del.key.scancode = Alpha::Engine::Key::Delete;
        if (view.handle(linked, del)) return fail("Delete captured from inspector");
        view.selectTitle(linked, 1);
        if (!view.handle(linked, del) || !data.load(linked.document().text) || data.broken ||
            data.nodes.size() != 2 || data.nodes[0].outputs.size() != 2 ||
            data.nodes[1].outputs.size() != 1 || data.nodes[0].outputs[0].target != "b" ||
            !data.nodes[0].outputs[0].alternate.empty() || linked.document().text.contains("node_16"))
            return fail("Linked node deletion failed");
        view.refresh(linked, 720, 480);
        del.key.repeat = true;
        if (!view.handle(linked, del)) return fail("Repeated Delete reached inspector");
        linked.undo(false);
        if (linked.document().text != source) return fail("Node deletion not undone in one step");
        linked.undo(true);
        linked.save();
        if (linked.dirty()) return fail(linked.info);
        ru = readDocumentFile(dir / "test.ru.json");
        if (!ru || ru->contains("node_16") || !data.load(*ru) || data.broken || data.nodes.size() != 2 ||
            data.nodes[0].outputs.size() != 2 || data.nodes[1].outputs.size() != 1 ||
            data.nodes[0].outputs[0].label.text != "Оставить" ||
            data.nodes[0].outputs[1].label.text != "Последний" ||
            data.nodes[1].outputs[0].label.text != "Конец")
            return fail("Deleted reply shifted translations");
        linked.undo(false);
        linked.save();
        ru = readDocumentFile(dir / "test.ru.json");
        if (linked.dirty() || !ru || *ru != translation)
            return fail("Cannot undo a saved translation deletion");
        linked.undo(true);
        if (!data.load(linked.document().text)) return fail("Invalid saved dialogue");
        data.removeChoice(changes(linked), data.nodes.front());
        if (!data.load(linked.document().text, view.graph_.profile) || data.removalBlock(1).empty())
            return fail("Deleting the only required reply should be blocked");
        return {};
    }
    static bool matches(const std::filesystem::path& path) {
        return path.extension() == ".json" && path.parent_path().filename() == "dialogues";
    }
    static bool editing(const ScriptInspector& editor) {
        return editor.active && matches(editor.document().path);
    }
    void draw(ScriptInspector& editor, Surface& ui, Box region, bool inTab = false) {
        const auto status = editor.document().storage().access(editor.document().path);
        const bool local = status.localSave;
        int w = region.w, h = std::max(1, region.h - 56 - (local ? 26 : 0));
        refresh(editor, w, h);
        ui.fill(region, Palette::inset);
        int x = region.x + 4, y = region.y + 4;
        auto button = [&](int size, std::string_view caption, bool enabled = true) {
            x += size + 3;
            return x <= region.x + w && ui.button({x - size - 3, y, size, 23}, caption, false, enabled);
        };
        if (!inTab) {
            if (button(58, "Scene")) {
                editor.hide();
                return;
            }
            if (button(78, "Open tab")) {
                openTab_ = path_;
                return;
            }
        }
        const auto checkoutLabel = Vcs::AccessHint::checkoutLabel(status);
        const bool canCheckout = Vcs::AccessHint::canCheckout(status);
        auto localNotice = [&] {
            const int bottom = region.y + region.h - 26;
            const Box notice{region.x, bottom, w, 26};
            ui.fill(notice, Palette::panel);
            Vcs::AccessHint::icon(ui, {region.x+4, bottom, 20, 26}, status);
            // In the workspace the inspector already supplies the manual action.
            ui.text({region.x+26, bottom, w-(inTab ? 128 : 32), 26}, Vcs::AccessHint::saveHint(status),
                    status.syncing || canCheckout ? Palette::heading : Palette::warning);
            if (inTab && ui.button({region.x+w-96, bottom+1, 91, 24}, checkoutLabel, false, canCheckout))
                checkout_ = path_;
            Vcs::AccessHint::draw(ui, path_, notice);
        };
        if (!graph_.error.empty()) {
            if (!editable_ && button(91, checkoutLabel, canCheckout)) checkout_ = path_;
            ui.text({region.x + 10, y + 32, w - 20, 25}, graph_.error, invalid);
            if (local) localNotice();
            return;
        }
        int count = int(graph_.roots.size());
        int change = button(25, "<", count > 1) ? -1 : std::exchange(pageStep_, 0);
        ui.text({x, y, 53, 23}, std::to_string(page_ + 1) + " / " + std::to_string(count), Palette::secondary, true);
        x += 53;
        if (button(25, ">", count > 1)) change = 1;
        bool fitAll = button(39, "Fit") || std::exchange(fitRequested_, false);
        if (change || fitAll) {
            if (move_.active() || selection_.active() || link_.active()) cancelGesture();
            page_ = (page_ + count + change) % count;
            selected_ = graph_.roots[page_];
            selection_.only(selected_);
            if (change && pin_.node < 0) selectTitle(editor, selected_);
            layout(w, h, true);
            if (fitAll) fit(w, h, .1f);
        }
        auto& node = graph_.nodes[selected_];
        if (std::exchange(focusRequested_, false)) {
            zoom_ = std::max(zoom_, 1.f);
            pan_ = {w * .5f - (positions_[selected_].x + width * .5f) * zoom_,
                    h * .5f - (positions_[selected_].y + height(node) * .5f) * zoom_};
        }
        Box access{x, y, region.x + w - x, 23};
        if (!editable_) {
            if (button(91, checkoutLabel, canCheckout)) checkout_ = path_;
            if (x + 20 <= region.x + w) Vcs::AccessHint::icon(ui, {x,y,20,23}, status);
            ui.text({x+24,y,region.x+w-x-28,23}, Vcs::AccessHint::title(status), Palette::warning);
        } else if (pin_.node >= 0) {
            auto& out = graph_.nodes[pin_.node].outputs[pin_.option];
            if (button(64, "Cancel")) {
                cancelConnection();
                return;
            }
            if (pin_.alternate || out.automatic) {
                if (button(68, "Unlink")) {
                    connect(editor, "");
                    return;
                }
            } else {
                for (auto& action : graph_.actions)
                    if (button(73, action)) {
                        connect(editor, action, true);
                        return;
                    }
            }
        } else {
            const bool single = selection_.ids().size() == 1;
            bool create = button(64, "+ Node");
            bool reply = button(68, "+ Reply", single && graph_.canReply(node));
            if (create || reply) {
                add(editor, reply);
                return;
            }
            if (button(64, "- Reply", single && graph_.canRemoveChoice(node))) {
                graph_.removeChoice(changes(editor), node);
                recenter_ = true;
                return;
            }
            if (button(64, "- Node", single && graph_.removalBlock(selected_).empty())) {
                eraseSelected(editor);
                return;
            }
            if (button(43, "Auto") || std::exchange(autoRequested_, false)) {
                cancelGesture();
                moves_ = {};
                for (int i : visible_)
                    saved_.reset(graph_.nodes[i].name.text);
                layoutIssue_ = !saved_.save();
                layout(w, h, true);
            }
        }
        hoverText_ = {};
        Box canvas{region.x, region.y + 30, w, h};
        ui.region(canvas, 0, 0, w, h, [&] {
            ui.fill({0, 0, w, h}, Palette::field);
            auto& m = ui.mouse;
            const bool captured = move_.active() || link_.active() || selection_.active();
            if (!captured && ui.gestures.wheel && ui.hover({0, 0, w, h})) {
                float old = zoom_;
                zoom_ = std::clamp(zoom_ * std::pow(1.1f, ui.gestures.wheel), .1f, 1.8f);
                pan_.x += (ui.gestures.wheelX - pan_.x) * (1 - zoom_ / old);
                pan_.y += (ui.gestures.wheelY - pan_.y) * (1 - zoom_ / old);
            }
            auto pan = ui.gestures.pressed & (Editor::MiddleButton | Editor::RightButton);
            if (!captured && pan && m.inside && !m.down) {
                panButton_ = pan;
                panned_ = false;
                grab_ = {m.x - pan_.x, m.y - pan_.y};
            }
            bool context{};
            if (panButton_) {
                panned_ |= std::abs(m.x - grab_.x - pan_.x) > 3 || std::abs(m.y - grab_.y - pan_.y) > 3;
                if (!(ui.gestures.held & panButton_)) {
                    context = panButton_ == Editor::RightButton && !panned_ && m.inside && !m.down && !m.pressed;
                    panButton_ = 0;
                } else if (panned_ || panButton_ == Editor::MiddleButton)
                    pan_ = {m.x - grab_.x, m.y - grab_.y};
            }
            if (move_.active()) updateMove(ui);
            int grid = std::max(22, int(48 * zoom_));
            for (int a = int(pan_.x) % grid; a < w; a += grid)
                ui.fill({a, 0, 1, h}, Palette::surface);
            for (int b = int(pan_.y) % grid; b < h; b += grid)
                ui.fill({0, b, w, 1}, Palette::surface);
            const bool begin = m.pressed && m.inside && !panButton_ && !captured;
            const auto pointer = m;
            if (begin) m = GraphDrag::pressPointer(ui);
            else if (link_.active()) m = GraphDrag::pointer(ui);
            const auto edge = edges(ui);
            const int clicked = begin && m.inside ? press(ui, editor, edge) : -1;
            m = pointer;
            if (begin && move_.active()) updateMove(ui);
            if (link_.active()) updateLink(editor, ui, edge);
            int target = pin_.node >= 0 && m.inside ? cardAt(m.x, m.y) : -1;
            if (target >= 0 && link_.active() &&
                (outputAt(target, m.x, m.y).node >= 0 || (target == pin_.node && !input(target).contains(m.x, m.y))))
                target = -1;
            for (int i : visible_)
                card(ui, editor, i, clicked == i, target == i);
            if (selection_.update(ui, [&](auto add) {
                    for (int i : visible_) add(i, bounds(i));
                }) && !selection_.active()) {
                selected_ = selection_.primary(selected_);
                if (!selection_.ids().empty()) select(editor, selected_, graph_.nodes[selected_].name);
            }
            if (context) openMenu(editor, ui, edge);
        });
        int bottom = canvas.y + h;
        ui.fill({region.x, bottom, w, 26}, Palette::surface);
        std::string hint = pin_.node >= 0  ? "Select a destination node"
                           : graph_.broken ? std::to_string(graph_.broken) + " missing links"
                                           : node.speaker + "   /   " + std::to_string(visible_.size()) +
                                                 (visible_.size() == 1 ? " node" : " nodes");
        ui.text({region.x + 9, bottom, w - 16, 26}, hint, graph_.broken ? invalid : Palette::secondary);
        if (layoutIssue_) {
            ui.fill({region.x, bottom, w, 26}, Palette::surface);
            ui.text({region.x + 9, bottom, w - 16, 26}, "Cannot load or save node positions", invalid);
        } else if (pin_.node >= 0) {
            const auto& output = graph_.nodes[pin_.node].outputs[pin_.option];
            const bool optional = pin_.alternate || output.automatic;
            ui.fill({region.x, bottom, w, 26}, Palette::surface);
            ui.text({region.x + 9, bottom, w - 16, 26},
                    fromOutput_ && link_.active() ? "Drop on a node to connect, or empty space to create    Esc   Cancel"
                    : optional ? "Drop the wire on empty space to unlink    Esc   Cancel"
                             : "Drop on a node or choose an action    Esc   Cancel",
                    Palette::secondary);
        } else if (selection_.ids().size() > 1) {
            ui.fill({region.x, bottom, w, 26}, Palette::surface);
            ui.text({region.x + 9, bottom, w - 16, 26}, std::to_string(selection_.ids().size()) +
                    " selected    Drag a title to move    Shift   Add    Ctrl   Toggle", Palette::secondary);
        } else if (focus_ == Focus::Title && editable_) {
            auto reason = graph_.removalBlock(selected_);
            ui.fill({region.x, bottom, w, 26}, Palette::surface);
            ui.text({region.x + 9, bottom, w - 16, 26},
                    reason.empty() ? "Delete   Remove node and incoming links" : reason,
                    reason.empty() ? Palette::secondary : Palette::warning);
        } else if (editor.dirty() && pin_.node < 0 && hoverText_.empty() && w >= 440) {
            ui.text({region.x + 165, bottom, w - 175, 26}, "Linked locales share transitions", Palette::warning);
        } else if (!hoverText_.empty() && pin_.node < 0) {
            ui.fill({region.x, bottom, w, 26}, Palette::surface);
            ui.text({region.x + 8, bottom, w - 16, 26}, shorten(hoverText_, (w - 14) / 8), Palette::text);
        } else if (w >= 440 && pin_.node < 0) {
            int right = region.x + w;
            ui.fill({right - 229, bottom + 9, 9, 9}, line);
            ui.text({right - 213, bottom, 69, 26}, "Next", line);
            ui.fill({right - 158, bottom + 9, 9, 9}, alternate);
            ui.text({right - 142, bottom, 80, 26}, "Alternate", alternate);
            ui.text({right - 58, bottom, 54, 26}, std::to_string(int(zoom_ * 100)) + "%", Palette::secondary);
        }
        if (local) localNotice();
        else if (!editable_) Vcs::AccessHint::draw(ui, path_, access);
    }
};
}
