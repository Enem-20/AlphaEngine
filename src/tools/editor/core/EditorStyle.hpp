#pragma once
#include "EditorProject.hpp"

#include "PanelLayout.hpp"
#include "EditorFrame.hpp"
#include "EditorStyleSource.hpp"
#include "EditorLayoutVM.hpp"

namespace Editor {

class EditorStyle {
    using Layout = EditorLayoutVM::Layout;
    using Node = EditorLayoutVM::Node;
    using Settings = EditorLayoutVM::Settings;
    EditorStyleSource source_;
    std::unique_ptr<Layout> layout_;
    unsigned tab_{};
    int scroll_{};
    bool stopped_{};
    bool safe_{};
    std::unique_ptr<Layout> candidate_;
    std::optional<EditorFrame::LayoutKey> key_;
    EditorFrame::Drawing cached_;
    Settings applied_;
    void apply(const Settings& s, Surface& ui, PanelLayout& panels) {
        ui.projectColors[Palette::panel] = s.panel;
        ui.projectColors[Palette::background] = s.background;
        ui.projectColors[Palette::button] = s.button;
        ui.projectColors[Palette::accent] = s.accent;
        ui.projectColors[Palette::text] = s.textColor;
        panels.configure(s.hierarchyWidth != applied_.hierarchyWidth ? s.hierarchyWidth : 0,
                         s.inspectorWidth != applied_.inspectorWidth ? s.inspectorWidth : 0,
                         s.bottomHeight != applied_.bottomHeight ? s.bottomHeight : 0);
        applied_ = s;
    }
    static void draw(Surface& ui, Node& node, Box box, bool enabled, auto&& command) {
        auto& control = node.control;
        if (node.kind == "Label")
            ui.text(box, control.text);
        else if (ui.button(box, control.text, false, enabled)) {
            control.clicked = true;
            if (control.action[0])
                command(std::string_view(control.action));
        }
    }

  public:
    void reloadCompiled() { source_.reloadCompiled(); }
    bool editing(const std::filesystem::path& path) const { return source_.editing(path); }
    bool example{};
    static constexpr auto legacy = R"(local count = ui:state(0)

ui:mount(Canvas{
    hierarchyWidth = 270,
    inspectorWidth = 300,
    bottomHeight = 166,
    Button{text="Focus", action="Focus"},
    Button{text="Grid", action="Grid"},
    Panel{text="Tools",
        Button{text="Fit", action="Fit"},
        Button{text="Count", onClick=function()
            count:set(count:get() + 1)
        end},
        Label{text=ui:bind(count, function()
            return string.format("Count %d", count:get())
        end)}
    }
})
)";
    std::string error;
    bool safe() const { return safe_; }
    bool enabled() const { return !safe_ && (candidate_ || (layout_ && !stopped_)); }
    void toggleSafe(Surface& ui, PanelLayout& panels) {
        key_.reset();
        safe_ = !safe_;
        if (safe_)
            ui.projectColors = Palette::walnut;
        else if (layout_)
            apply(layout_->settings, ui, panels);
    }
    void refresh(const DraftSource auto& doc, EditorFrame& frame, PlayModules& modules) {
        auto status = source_.refresh(doc, example, modules, [&](const std::string& code) {
            auto next = std::make_unique<Layout>();
            auto loaded = next->open(code, &frame);
            if (loaded) candidate_ = std::move(next);
            return loaded;
        });
        if (!status) return;
        error.clear();
        if (!*status) {
            candidate_.reset();
            error = status->error();
        }
    }
    void accept(Surface& ui, PanelLayout& panels) {
        auto next = std::move(candidate_);
        apply(next->settings, ui, panels);
        if (tab_ > next->nodes.size() || (tab_ && next->nodes[tab_ - 1].kind != "Panel"))
            tab_ = 0;
        layout_ = std::move(next);
        stopped_ = false;
        scroll_ = 0;
    }
    bool update(float dt, Surface& ui, PanelLayout& panels, EditorFrame& frame) {
        if (!enabled())
            return false;
        auto* next = candidate_ ? candidate_.get() : layout_.get();
        auto key = frame.cacheKey();
        if (!candidate_ && key && key == key_ && next->nodes.size() <= 1) {
            frame.drawing = std::move(cached_);
            frame.retain = true;
            return true;
        }
        key_.reset();
        auto status = next->update(dt, &frame);
        if (!status) {
            error = source_.filename() + " - " + status.error();
            if (candidate_)
                candidate_.reset();
            else {
                stopped_ = true;
                ui.projectColors = Palette::walnut;
            }
            return false;
        }
        if (frame.retain && !frame.flags.dragging && frame.requests.empty())
            key_ = key;
        if (candidate_)
            accept(ui, panels);
        else
            apply(layout_->settings, ui, panels);
        return true;
    }
    void finish(EditorFrame& frame) {
        if (key_ && frame.retain)
            cached_ = std::move(frame.drawing);
    }
    void toolbar(Surface& ui, int x, int end, bool edit, auto&& command) {
        if (!layout_ || !enabled())
            return;
        for (auto& node : layout_->nodes) {
            if (node.position.parent != 1 || node.kind == "Panel")
                continue;
            int width = std::clamp(18 + int(std::strlen(node.control.text)) * 8, 52, 142);
            if (x + width > end)
                break;
            draw(ui, node, {x, 7, width, 24}, edit && !stopped_, command);
            x += width + 4;
        }
    }
    static Status evaluate(const std::string& code, EditorFrame& frame, GameLua::State<16384>& state) {
        Layout vm;
        if (auto result = vm.open("function Update(dt) " + code + "\nend", &frame); !result)
            return result;
        return vm.evaluate(frame, state);
    }
    static Status checkRedraws(const std::string& code, auto makeFrame) {
        Layout test;
        auto first = makeFrame();
        auto load = test.open(code + R"(
function Update(dt)
    local rows = {}
    for i=1,512 do rows[i]={i,i+1,i+2} end
end)", &first);
        if (!load) return load;
        for (int i = 0; i < 120; ++i) {
            auto frame = makeFrame();
            if (auto status = test.update(1.f / 60, &frame); !status)
                return fail("Lua redraw " + std::to_string(i) + " - " + status.error());
        }
        return {};
    }
    static Status checkFrame(const std::string& code, EditorFrame& frame) {
        Layout test;
        if (auto result = test.open(code, &frame); !result)
            return result;
        return test.update(1.f / 60, &frame);
    }
    static Status check() {
        Layout layout;
        auto result = layout.open(legacy);
        if (!result)
            return result;
        auto count = std::ranges::find_if(layout.nodes, [](auto& n) {
            return n.kind == "Button" && std::string_view(n.control.text) == "Count";
        });
        if (count == layout.nodes.end())
            return fail("Missing Lua action");
        count->control.clicked = true;
        if (auto status = layout.update(0); !status)
            return status;
        if (auto status = layout.update(0); !status)
            return status;
        if (std::string_view(layout.nodes.back().control.text) != "Count 1")
            return fail("Editor binding failed");
        Layout invalid;
        if (invalid.open("ui:mount(Canvas{Panel{Panel{}}})"))
            return fail("Invalid editor panel accepted");
        return {};
    }
    bool hasTabs() const {
        return enabled() && layout_ &&
               std::ranges::any_of(layout_->nodes, [](const auto& node) { return node.kind == "Panel"; });
    }
    bool tabs(Surface& ui, Box box, bool edit, auto&& command) {
        if (!layout_ || !enabled())
            return false;
        const auto x = box.x, y = box.y;
        int left = x + 89;
        bool any = false;
        for (unsigned i = 0; i < layout_->nodes.size(); ++i) {
            auto& node = layout_->nodes[i];
            if (node.kind != "Panel")
                continue;
            if (left + 91 > x + box.w - 78)
                break;
            any = true;
            if (ui.button({left, y + 2, 89, 22}, node.control.text, tab_ == i + 1)) {
                tab_ = i + 1;
                scroll_ = 0;
            }
            left += 91;
        }
        if (!any)
            tab_ = 0;
        else if (ui.button({x + 3, y + 2, 84, 22}, "Console", !tab_))
            tab_ = 0;
        if (!tab_)
            return false;
        const auto count =
            std::ranges::count_if(layout_->nodes, [&](auto& n) { return n.position.parent == tab_; });
        const int columns = std::max(1, (box.w - 12) / 145), rows = std::max(1, (box.h - 33) / 30);
        scroll_ =
            std::clamp(scroll_ + ui.scroll(box), 0, std::max(0, (int(count) + columns - 1) / columns - rows));
        int index = -scroll_ * columns;
        for (auto& node : layout_->nodes) {
            if (node.position.parent != tab_)
                continue;
            int pos = index++;
            if (pos < 0 || pos >= columns * rows)
                continue;
            draw(ui, node, {x + 8 + pos % columns * 145, y + 33 + pos / columns * 30, 139, 25},
                 edit && !stopped_, command);
        }
        return true;
    }
};
}
