#pragma once
#include "EditorProject.hpp"

#include "ScenePreview.hpp"
#include "PanelLayout.hpp"
#include "EditorFrame.hpp"

namespace Editor {

class EditorStyle {
    struct Settings {
        unsigned panel{0x383838}, background{0x303030}, button{0x404040}, accent{0x325d89},
            textColor{0xd0d0d0};
        int hierarchyWidth{}, inspectorWidth{}, bottomHeight{};
    };
    struct Control {
        char text[96]{}, action[32]{};
        bool clicked{};
    };
    struct Placement {
        unsigned parent{};
    };
    struct Node {
        std::string kind;
        Placement position;
        Control control;
    };
    class Layout {
        Transform target_;
        bool sealed_{};
        EditorFrame* frame_{};
        GameLua script_;
        Node* get(unsigned id) { return id && id <= nodes.size() ? &nodes[id - 1] : nullptr; }
        bool component(unsigned id, const char* type, bool add) {
            if (id >= EditorFrame::base)
                return !add && (frame_ ? frame_->contains(id, type) : id == EditorFrame::base);
            auto* n = get(id);
            if (!n)
                return false;
            if (!type)
                return true;
            if (add && sealed_)
                return false;
            if (!std::strcmp(type, "RectTransform"))
                return true;
            if (add && n->kind.empty())
                n->kind = type;
            return n->kind == type;
        }
        bool field(unsigned id, const char* type, const char* key, double& value, bool write, bool* boolean,
                   const char** text, std::size_t* length) {
            auto* n = get(id);
            if (id >= EditorFrame::base && write && !sealed_ &&
                (!key || (std::strcmp(key, "slot") && std::strcmp(key, "type"))))
                return false;
            if (id >= EditorFrame::base)
                return frame_ && frame_->field(id, type, key, value, write, boolean, text, length);
            if (!n || !type || !key)
                return false;
            auto access = [&]<class T>(T& item) {
                return Alpha::Engine::detail::sceneFields<T, true>(&item, type, key, value, write, boolean,
                                                                   text, length);
            };
            if (!std::strcmp(type, "RectTransform"))
                return (!sealed_ || !write) && access(n->position);
            if (type != n->kind)
                return false;
            if (n->kind == "Canvas")
                return access(settings);
            if (write && !std::strcmp(key, "clicked"))
                return false;
            return access(n->control);
        }

      public:
        Settings settings;
        std::vector<Node> nodes;
        ~Layout() { (void)script_.close(); }
        Status open(const std::string& source, EditorFrame* frame = nullptr) {
            frame_ = frame;
            PortableLua::Widgets widgets{
                this,
                [](unsigned i) -> const char* {
                    constexpr const char* names[]{
                        "Canvas",    "Panel",     "Button",  "Label", "RectTransform", "Toolbar", "History",
                        "StatusBar", "Hierarchy", "Project", "Scene", "Inspector",     "Console", "Row",
                        "Column",    "Tabs",      "Custom",  "Space", "Field",         "Output", "Terminal"};
                    return i < std::size(names) ? names[i] : nullptr;
                },
                [](void* p) -> unsigned {
                    auto& self = *static_cast<Layout*>(p);
                    if (self.sealed_ || self.nodes.size() >= 128)
                        return 0;
                    self.nodes.emplace_back();
                    return unsigned(self.nodes.size());
                },
                [](void*, unsigned) { return false; },
                [](void* p, unsigned id, const char* type, bool add) {
                    return static_cast<Layout*>(p)->component(id, type, add);
                },
                [](void* p, unsigned id, const char* type, const char* key, double& value, bool write,
                   bool* boolean, const char** text, std::size_t* length) {
                    return static_cast<Layout*>(p)->field(id, type, key, value, write, boolean, text, length);
                }};
            auto prelude = readDocumentFile(Editor::project.root / "tools/editor/Editor.lua");
            if (!prelude)
                return fail(prelude.error());
            std::ranges::replace(*prelude, '\n', ' ');
            *prelude += " do " + source +
                        "\nend local update=Update function Update(dt) if update then update(dt) end "
                        "editorFrame(dt,update) end";
            auto status = script_.open(prelude->data(), unsigned(prelude->size()), target_, widgets, 1024 * 1024);
            frame_ = nullptr;
            if (!status)
                return status;
            sealed_ = true;
            if (nodes.empty())
                return {};
            if (nodes.front().kind != "Canvas")
                return fail("Expected ui:mount(Canvas{...})");
            for (unsigned i = 1; i < nodes.size(); ++i) {
                auto& n = nodes[i];
                auto* parent = get(n.position.parent);
                if (!parent || n.position.parent > i ||
                    (parent->kind != "Canvas" && parent->kind != "Panel") ||
                    (n.kind != "Button" && n.kind != "Label" &&
                     !(n.kind == "Panel" && parent->kind == "Canvas")))
                    return fail("Expected Canvas with buttons and panels containing buttons or labels");
            }
            return {};
        }
        Status evaluate(EditorFrame& frame, GameLua::State<16384>& state) {
            if (state.size) {
                if (auto result = script_.loadState(state); !result)
                    return result;
            }
            if (auto result = update(0, &frame); !result)
                return result;
            return script_.saveState(state);
        }
        Status update(float dt, EditorFrame* frame = nullptr) {
            frame_ = frame;
            auto status = script_.update(dt);
            frame_ = nullptr;
            for (auto& node : nodes)
                node.control.clicked = false;
            return status;
        }
    };
    LuaSources files_;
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
        ui.theme = {s.panel, s.background, s.button, s.accent, s.textColor};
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
    static auto path() { return Editor::project.root / "editor/ui.lua"; }
    static auto initial() { return Editor::project.root / "tools/editor/Default.lua"; }
    static auto examplePath() { return Editor::project.root / "tools/editor/Inspector.lua"; }
    bool example{};
    static constexpr auto legacy = R"(local count = ui:state(0)

ui:mount(Canvas{
    panel = 0x383838,
    background = 0x303030,
    button = 0x404040,
    accent = 0x325d89,
    textColor = 0xd0d0d0,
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
            ui.theme = {};
        else if (layout_)
            apply(layout_->settings, ui, panels);
    }
    void refresh(const CodeDocument& doc, EditorFrame& frame) {
        std::error_code ec;
        auto file = example ? examplePath() : path();
        if (!example && !(doc.path == path() && doc.dirty()) && !std::filesystem::exists(path(), ec) && !ec)
            file = initial();
        files_.add(file, doc);
        if (!files_.changed())
            return;
        candidate_.reset();
        error.clear();
        auto next = std::make_unique<Layout>();
        auto status = files_.load([&](const auto& source) { return next->open(source, &frame); });
        if (!status) {
            error = status.error();
            return;
        }
        candidate_ = std::move(next);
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
            error = std::string(example ? "Inspector.lua" : "editor/ui.lua") + " - " + status.error();
            if (candidate_)
                candidate_.reset();
            else {
                stopped_ = true;
                ui.theme = {};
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
