#pragma once

#include <Alpha/Engine/WidgetTree.hpp>

#if ALPHA_HAS_STATIC_REFLECTION && !ALPHA_PS1
#include <Alpha/Json/Json.hpp>
#include <map>

namespace Alpha::Engine::UI {

class JsonScreen {
    WidgetTree tree_;
    std::map<std::string, unsigned, std::less<>> ids_;

    bool property(unsigned id, const char* type, const char* key, const Json::Value& input) {
        if (auto* s = input.getIf<std::string>())
            return !s->contains('\0') && tree_.set(id, type, key, s->c_str());
        if (auto* b = input.getIf<bool>()) return tree_.set(id, type, key, *b);
        if (auto* n = input.getIf<double>()) return tree_.set(id, type, key, *n);
        if (auto* n = input.getIf<std::int64_t>()) return tree_.set(id, type, key, *n);
        if (auto* n = input.getIf<std::uint64_t>()) return tree_.set(id, type, key, *n);
        return false;
    }

    Status append(const Json::Value& node, unsigned parent, unsigned depth, std::string_view theme,
                  WidgetTree::StyleContext branch) {
        auto* fields = node.getIf<Json::Object>();
        auto* kind = node.find("type");
        auto* name = kind ? kind->getIf<std::string>() : nullptr;
        if (!fields || !name || name->contains('\0') || depth >= 32)
            return fail("Invalid UI tree");
        const char* type = *name == "Text" ? "Label" : *name == "Image" ? "Icon" : name->c_str();
        if (node.find("size") && node.find("fontSize")) return fail("Duplicate UI text size");
        const auto id = tree_.node(type, parent);
        if (!id) return fail("Cannot create UI component: " + *name);
        std::string_view local, scope;
        for (const auto& [key, value] : *fields) {
            if (key == "style" || key == "theme" || key == "scope") {
                auto* token = value.getIf<std::string>();
                if (!token || (key == "theme" && parent)) return fail("Invalid UI " + key);
                if (key == "style") local = *token;
                else if (key == "scope") scope = *token;
                else if (theme.empty()) theme = *token;
                continue;
            }
            if (key == "type" || key == "children") continue;
            if (key == "id") {
                auto* token = value.getIf<std::string>();
                if (!token || token->empty() || token->contains('\0') || !ids_.emplace(*token, id).second)
                    return fail("Invalid or duplicate UI id");
                continue;
            }
            if (key == "parent" || key.contains('\0') || !property(id, type, key.c_str(), value))
                return fail("Invalid UI property: " + *name + "." + key);
        }
        if ((!theme.empty() || !local.empty() || !scope.empty() || !branch.direct.empty()) &&
            !tree_.style(id, theme, local, scope, branch))
            return fail("Unknown UI theme, style or scope");
        if (auto* children = node.find("children")) {
            auto* rows = children->getIf<Json::Array>();
            if (!rows) return fail("Expected UI children array");
            for (const auto& child : *rows)
                if (auto status = append(child, id, depth + 1, theme, branch); !status) return status;
        }
        return {};
    }

public:
    explicit JsonScreen(GameCanvas& canvas) : tree_(canvas) {}
#if ALPHA_EDITOR
    void palettes(std::span<const WidgetStyle> colors) { tree_.previewStyles = colors; }
#endif
    [[nodiscard]] Status open(std::string_view source, std::string_view theme = {}) {
        if (!tree_.empty()) return fail("UI already open");
        auto document = Json::Codec{}.parse(source);
        if (!document) return fail(document.error());
        WidgetTree::Mount mount(tree_);
        auto status = append(*document, 0, 0, theme, {});
        if (status && !mount.finish()) status = fail("Invalid UI column");
        if (!status) close();
        return status;
    }
    ~JsonScreen() { close(); }
    [[nodiscard]] Status setMaterial(const char* source) { return tree_.setMaterial(source); }
    int ordinal(unsigned id) { return tree_.ordinal(id); }
    bool owns(unsigned id) { return tree_.find(id) != nullptr; }
    GameCanvas::Object* find(std::string_view key) {
        auto it = ids_.find(key);
        return it == ids_.end() ? nullptr : tree_.find(it->second);
    }
    void close() {
        ids_.clear();
        tree_.clear();
    }
};

}
#endif
