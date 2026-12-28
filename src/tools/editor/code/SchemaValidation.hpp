#pragma once
#include "SchemaCatalog.hpp"
#include "SchemaModel.hpp"
#include <Alpha/Engine/Authoring/JsonSource.hpp>
#include <Alpha/Engine/UI.hpp>

namespace Editor::Schema {
inline bool Field::accepts(const Value& value) const {
    if (kind == Kind::Style) return value.getIf<std::string>() || value.getIf<Object>();
    if (kind == Kind::Pair || kind == Kind::Quad) {
        auto list = value.getIf<Array>();
        return list && list->size() == (kind == Kind::Pair ? 2u : 4u) && std::ranges::all_of(*list, [&](const Value& item) {
            auto n = number(item);
            return n && inRange(*n);
        });
    }
    if (kind == Kind::Children) return value.getIf<Array>();
    if (kind == Kind::Boolean) return value.getIf<bool>();
    if (kind == Kind::Flag && value.getIf<bool>()) return true;
    if (auto text = value.getIf<std::string>()) {
        if (binding && text->size() >= 3 && text->front() == '{' && text->back() == '}')
            return View(*text).substr(1, text->size() - 2).find_first_of("{}: \t\n\r") == View::npos && !text->contains('\0');
        if (kind == Kind::Sprite)
            return text->empty() || (text->starts_with("ui/") && !text->contains("..") &&
                                     !text->contains('\\') && !text->contains('\0'));
        if (kind == Kind::Color || kind == Kind::Rgba) {
            std::uint32_t rgba{};
            return (kind == Kind::Color || text->size() == 9) &&
                   Alpha::Engine::UI::parseColor(text->data(), text->size(), rgba);
        }
        return kind == Kind::String && !text->contains('\0') && (!capacity || text->size() < capacity) &&
               (values.empty() || std::ranges::contains(values, value));
    }
    if (kind == Kind::String || kind == Kind::Sprite || kind == Kind::Rgba) return false;
    auto n = number(value);
    if (!n || (kind != Kind::Number && std::trunc(*n) != *n)) return false;
    if (!inRange(*n)) return false;
    if (kind == Kind::Color) return *n >= 0 && *n <= 4294967295.;
    return values.empty() || std::ranges::any_of(values, [&](const auto& item) { return number(item) == n; });
}

class Validation {
    using Source = Alpha::Engine::Authoring::JsonSource;
    const Records& types_;
    const Value* invalid_{};
    std::string message_;

    bool fail(const Value& target, std::string message) {
        invalid_ = &target;
        message_ = std::move(message);
        return false;
    }
    bool panel(const Value& node) {
        const auto* object = node.getIf<Object>();
        if (!object) return fail(node, "Expected a named UI panel");
        auto type = string(node, "type");
        const auto& spec = panels().panel(type ? View(*type) : View{});
        for (const auto& [key, value] : *object)
            if (auto field = spec.field(key); field && !field->accepts(value))
                return fail(value, "Expected " + field->hint);
        auto item = [&](View name, unsigned i, double fallback) {
            auto field = node.find(name);
            return field ? *number((*field->getIf<Array>())[i]) : fallback;
        };
        for (unsigned i = 0; i < 2; ++i) {
            if (item("anchorMin", i, 0) > item("anchorMax", i, 1))
                return fail(*node.find("anchorMin"), "Panel anchorMin exceeds anchorMax");
            if (item("border", i, 0) + item("border", i+2, 0) > item("spriteSize", i, 16))
                return fail(*node.find("border"), "Panel border exceeds spriteSize");
        }
        auto size = node.find("fontSize");
        auto minimum = node.find("minFontSize");
        if (minimum && *number(*minimum) > (size ? *number(*size) : 24))
            return fail(*minimum, "Panel minFontSize exceeds fontSize");
        return true;
    }
    bool layout(const Value& root) {
        const auto* items = root.getIf<Object>();
        if (!items || items->empty() || items->size() > 1024) return fail(root, "Expected a named UI layout");
        bool found{};
        for (const auto& [name, value] : *items) {
            if (auto field = panels().root.field(name)) {
                if (!field->accepts(value)) return fail(value, "Expected " + field->hint);
                continue;
            }
            if (name.empty()) return fail(value, "Empty panel name");
            if (!panel(value)) return false;
            found = true;
            auto current = &value;
            for (unsigned depth = 0; ; ++depth) {
                auto parent = string(*current, "parent");
                if (!parent || parent->empty()) break;
                auto next = root.find(*parent);
                if (!next || panels().root.field(*parent)) return fail(*current->find("parent"), "Missing parent panel");
                if (depth >= 32 || next == &value) return fail(*current->find("parent"), "Panel parent cycle or depth limit");
                current = next;
            }
        }
        return found || fail(root, "Expected at least one panel");
    }
    bool widget(const Value& node, unsigned depth) {
        auto type = string(node, "type");
        if (!type) return fail(node, "Expected widget type");
        const auto* record = find(types_, *type);
        if (!record) return fail(*node.find("type"), "Unknown widget: " + *type);
        if (depth >= 32) return fail(node, "UI tree exceeds 32 levels");
        for (const auto& [name, value] : *node.getIf<Object>()) {
            if (name == "type") continue;
            if (name == "size" && node.find("fontSize")) return fail(value, "Duplicate UI text size");
            if (depth && (name == "theme" || name == "screen")) return fail(value, name + " belongs on the root widget");
            auto field = record->field(name);
            if (!field) return fail(value, "Unknown widget property: " + *type + "." + name);
            if (!field->accepts(value)) return fail(value, "Expected " + field->hint);
            if (field->kind == Kind::Children)
                for (const auto& child : *value.getIf<Array>())
                    if (!widget(child, depth + 1)) return false;
        }
        return true;
    }
    bool component(const Value& entry) {
        auto type = string(entry, "type");
        if (!type || type->empty()) return fail(entry, "Expected component type");
        auto* record = find(types_, *type);
        auto fields = entry.find("fields");
        if (!fields) return true;
        auto list = fields->getIf<Array>();
        if (!list) return fail(*fields, "Expected component fields array");
        for (const auto& item : *list) {
            const auto* name = string(item, "name");
            if (!name || name->empty()) return fail(item, "Expected component field name");
            const auto* value = item.find("value");
            if (!value) return fail(item, "Missing component field value");
            if (!record) continue;
            const auto* field = record->field(*name);
            if (!field) return fail(*item.find("name"), "Unknown component field: " + *type + "." + *name);
            if (!field->accepts(*value)) return fail(*value, "Expected " + field->hint);
        }
        return true;
    }
    void scene(const Value& root) {
        auto objects = root.find("objects");
        if (!objects || !objects->getIf<Array>()) {
            fail(root, "Expected scene objects array");
            return;
        }
        for (const auto& object : *objects->getIf<Array>()) {
            if (!object.getIf<Object>()) {
                fail(object, "Expected a scene object");
                return;
            }
            auto components = object.find("components");
            if (!components) continue;
            auto list = components->getIf<Array>();
            if (!list) {
                fail(*components, "Expected components array");
                return;
            }
            for (const auto& entry : *list)
                if (!component(entry)) return;
        }
    }
    std::optional<std::size_t> offset(const Value& node, const Source::Span& span) const {
        if (&node == invalid_) return span.range.begin;
        const auto* items = node.getIf<Array>();
        for (std::size_t i = 0; i < span.children.size(); ++i) {
            const auto& part = span.children[i];
            if (items && i >= items->size()) break;
            const auto* child = items ? &(*items)[i] : node.find(part.key);
            if (child)
                if (auto result = offset(*child, part)) return result;
        }
        return {};
    }

  public:
    explicit Validation(const Records& records) : types_(records) {}
    std::optional<SchemaCatalog::Issue> check(Format format, View source, const Value& root) {
        if (format == Format::Widgets || format == Format::Layout) {
            if (types_.empty()) return {};
            if (string(root, "type") || (root.find("children") && root.find("children")->getIf<Array>())) widget(root, 0);
            else if (format == Format::Layout) layout(root);
        } else scene(root);
        if (!invalid_) return {};
        Value parsed;
        auto spans = Source::parse(source, parsed);
        auto at = spans ? offset(root, *spans) : std::nullopt;
        return SchemaCatalog::Issue{at.value_or(0), std::move(message_)};
    }
};
}
