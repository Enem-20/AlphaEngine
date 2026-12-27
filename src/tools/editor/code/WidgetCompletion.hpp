#pragma once

#include <Alpha/Engine/WidgetTree.hpp>
#include "WidgetSymbols.hpp"
#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>
#include <vector>

namespace Editor {

class WidgetCompletion {
    using View = std::string_view;
    struct Property {
        View name;
        std::string hint;
    };
    struct Type {
        View name;
        std::vector<Property> fields;
    };
    static const auto& types() {
        static const auto result = [] {
            std::vector<Type> list;
#if ALPHA_HAS_STATIC_REFLECTION
            using namespace Alpha::Engine::UI;
            WidgetSchema::eachWidget([&]<class T>(View name) {
                auto& type = list.emplace_back(name);
                auto add = [&](View key, View kind) {
                    type.fields.push_back({key, std::string(name) + "." + std::string(key) + "  " + std::string(kind)});
                };
                WidgetSchema::properties<T>([&]<std::meta::info member> {
                    using Value = Alpha::Engine::binary::FieldType<member>;
                    constexpr auto key = std::meta::identifier_of(member);
                    add(key, WidgetSchema::color(member) ? "color #RRGGBB[AA]" :
                             std::is_array_v<Value> ? "string" : std::is_same_v<Value, bool> ? "bool" :
                             std::is_integral_v<Value> ? "integer" : "float");
                    if (key == "size") add("fontSize", "float");
                });
                for (auto key : {"id","style","scope","attachTo","readFrom","writeTo"}) add(key, "string");
                if (name == "Canvas" || name == "Column" || Arrangement::accepts(name)) {
                    add("screen", "string");
                    add("theme", "string");
                }
                std::ranges::sort(type.fields, {}, &Property::name);
            });
#endif
            return list;
        }();
        return result;
    }
    static View trim(View token) {
        return token.substr(0, token.find_last_not_of(" \t\n\r") + 1);
    }
    static View tail(View token) {
        token = trim(token);
        auto i = token.size();
        while (i && (std::isalnum(static_cast<unsigned char>(token[i-1])) || token[i-1] == '_')) --i;
        return token.substr(i);
    }
    static View quoted(View head) {
        auto q = head.find_first_of("\"'");
        if (q == head.npos) return {};
        auto end = head.find(head[q], q + 1);
        return end == head.npos ? View{} : head.substr(q + 1, end - q - 1);
    }
    static const Type* find(View kind) {
        if (kind == "Text") kind = "Label";
        if (kind == "Image") kind = "Icon";
        for (auto& type : types()) if (kind == type.name) return &type;
        return nullptr;
    }
    static const Type* component(View expression) {
        auto call = expression.rfind("getComponent");
        if (call == expression.npos) call = expression.rfind("addComponent");
        if (call == expression.npos) return nullptr;
        auto args = expression.substr(call + 12);
        if (args.starts_with('<')) return find(tail(args.substr(1, args.find('>') - 1)));
        return find(quoted(args));
    }
    static const Type* owner(View source, bool lua, bool json) {
        if (source.ends_with('.') || source.ends_with("->")) {
            source.remove_suffix(source.back() == '.' ? 1 : 2);
            if (source.ends_with(')')) return component(source.substr(source.find_last_of("\n;") + 1));
            auto name = tail(source);
            if (name.empty()) return nullptr;
            auto before = source.substr(0, source.size() - name.size());
            while (!before.empty()) {
                auto at = before.rfind(name);
                if (at == before.npos) break;
                auto after = before.substr(at + name.size());
                before = before.substr(0, at);
                if (tail(before.substr(before.find_last_of(" \n\t;") + 1)).size()) continue;
                auto equal = after.find_first_not_of(" \t");
                if (equal != after.npos && after[equal] == '=')
                    return component(after.substr(0, after.find_first_of("\n;")));
            }
            return nullptr;
        }
        if (!lua && !json) {
            auto set = source.rfind(".set(");
            if (set != source.npos && source.substr(set).find_first_of(");") == View::npos)
                return find(quoted(source.substr(set)));
            if (!source.ends_with('.')) return nullptr;
        }
        if (json && source.ends_with('"')) source.remove_suffix(1);
        source = trim(source);
        if (!source.ends_with('{') && !source.ends_with(',')) return nullptr;
        unsigned depth{};
        for (auto i = source.size(); i--;) {
            if (source[i] == '}') ++depth;
            if (source[i] != '{') continue;
            if (depth) { --depth; continue; }
            if (lua) return find(tail(source.substr(0, i)));
            auto fields = source.substr(i + 1);
            fields = fields.substr(0, fields.find_first_of("{["));
            auto type = fields.find("\"type\"");
            return type == fields.npos ? nullptr : find(quoted(fields.substr(type + 6)));
        }
        return nullptr;
    }
public:
    static View hint(View owner, View key) {
        if (const auto* type = find(owner)) {
            auto it = std::ranges::lower_bound(type->fields, key, {}, &Property::name);
            if (it != type->fields.end() && it->name == key) return it->hint;
        }
        return {};
    }

    static bool suggest(View source, View prefix, bool lua, bool json, std::string& context,
                        std::vector<std::string>& choices) {
        source = source.substr(source.size() > 4096 ? source.size() - 4096 : 0);
        auto offer = [&](View value) {
            if (value != prefix && value.starts_with(prefix)) choices.emplace_back(value);
        };
        if (source.ends_with('"') || source.ends_with('\'')) {
            auto head = trim(source.substr(0, source.size() - 1));
            auto call = head.rfind("widget(");
            if (call != head.npos && call && (head[call-1] == '.' || head[call-1] == ':')) {
                auto args = head.substr(call + 7);
                if (args.empty() || (args.ends_with(',') && !args.contains(')'))) {
                    WidgetSymbols::shared().complete(quoted(args), offer);
                    if (!choices.empty()) return true;
                }
            }
            if (head.ends_with("getComponent(") || head.ends_with("addComponent(") || head.ends_with(".node(") ||
                (json && head.ends_with(':') && trim(head.substr(0,head.size()-1)).ends_with("\"type\""))) {
                for (auto& entry : types()) offer(entry.name);
                return true;
            }
            if (head.ends_with(':') || head.ends_with('=')) {
                head = trim(head.substr(0, head.size() - 1));
                if (head.ends_with('"')) head.remove_suffix(1);
                auto name = tail(head);
                if (name == "attachTo" || name == "readFrom" || name == "writeTo") {
                    WidgetSymbols::shared().complete({}, offer);
                    return true;
                }
                if (name == "scope") {
                    for (auto scope : {"Self","Subtree","Children","Descendants"}) offer(scope);
                    return true;
                }
                if (name == "theme" || name == "style") {
                    offer("Original");
                    if (name == "style") offer("Inherit");
                    for (auto& style : Alpha::Engine::UI::widgetStyles) offer(style.name);
                    return true;
                }
            }
        }
        if (source.ends_with('#')) {
            auto start = source.find_last_of("\"'=");
            if (start != source.npos) {
                WidgetSymbols::shared().complete(source.substr(start + 1, source.size() - start - 2), offer);
                if (!choices.empty()) return true;
            }
        }
        auto* type = owner(source, lua, json);
        if (!type) return false;
        context = type->name;
        for (const auto& field : type->fields) offer(field.name);
        if (json) {
            offer("type");
            offer("children");
        }
        if (lua && !source.ends_with('.')) {
            if (type->name == "Button") offer("onClick");
            if (type->name == "Slider") offer("onChange");
        }
        return true;
    }
};
}
