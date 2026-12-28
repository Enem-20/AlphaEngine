#pragma once
#include "Palette.hpp"
#include "EditorFrame.hpp"
#include "EditorProject.hpp"
#include <Alpha/Engine/GameLua.hpp>

namespace Editor {
struct EditorLayoutVM {
    struct Settings {
        unsigned panel{Palette::walnut[Palette::panel]}, background{Palette::walnut[Palette::background]},
            button{Palette::walnut[Palette::button]}, accent{Palette::walnut[Palette::accent]},
            textColor{Palette::walnut[Palette::text]};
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
            Alpha::Engine::Authoring::PropertyAccess property{value, write, boolean, text, length};
            if (!std::strcmp(type, "RectTransform"))
                return (!sealed_ || !write) && property.access(n->position, key);
            if (type != n->kind)
                return false;
            if (n->kind == "Canvas")
                return property.access(settings, key);
            if (write && !std::strcmp(key, "clicked"))
                return false;
            return property.access(n->control, key);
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
                        "StatusBar", "Hierarchy", "Project", "Scene", "Inspector",     "Console", "Row", "MenuBar",
                        "Column",    "Tabs",      "Custom",  "Space", "Field",         "Output", "Terminal",
                        "Profiler", "Debug", "CodeNavigation"};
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
};
}
