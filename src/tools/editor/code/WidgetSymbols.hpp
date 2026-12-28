#pragma once
#include "CodeKind.hpp"

#include "CrossSymbols.hpp"

namespace Editor {
class WidgetSymbols {
    using View = std::string_view;
    static View trim(View value) { return value.substr(0, value.find_last_not_of(" \t\r\n") + 1); }
    static View field(View head) {
        head = trim(head);
        if (!head.ends_with(':') && !head.ends_with('=')) return {};
        head = trim(head.substr(0, head.size() - 1));
        if (head.ends_with('"')) head.remove_suffix(1);
        return head.substr(head.find_last_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_0123456789") + 1);
    }
    static View first(View args) {
        if (!args.starts_with('"') && !args.starts_with('\'')) return {};
        auto end = args.find(args.front(), 1);
        if (end == args.npos || trim(args.substr(0, args.size() - 1)).size() != end + 1) return {};
        return args.substr(1, end - 1);
    }
    static bool components(View source) {
        auto field = source.rfind("\"components\"");
        if (field == source.npos) return false;
        int depth{};
        bool quote{};
        for (auto i = field; i < source.size(); ++i) {
            auto c = source[i];
            if (quote && c == '\\') ++i;
            else if (c == '"') quote = !quote;
            else if (!quote && c == '[') ++depth;
            else if (!quote && c == ']' && --depth <= 0) return false;
        }
        return depth == 1;
    }

  public:
    static CrossSymbols& shared() { return CrossSymbols::shared(); }
    static bool component(View source, bool json) {
        if (json) {
            auto key = field(source);
            return key == "component" || key == "componentType" ||
                   ((key == "type" || source.ends_with('[') || source.ends_with(',')) && components(source));
        }
        return source.ends_with("getComponent(") || source.ends_with("addComponent(") ||
               source.ends_with("hasComponent(") || source.ends_with("removeComponent(") ||
               source.ends_with("component(") || source.ends_with("componentType(");
    }
    static bool suggest(CrossSymbols& index, View source, bool json, auto&& offer, CodeKind* kind = nullptr) {
        if (source.empty()) return false;
        if (source.ends_with("Components::") || source.ends_with("getComponent<") ||
            source.ends_with("addComponent<") || source.ends_with("removeComponent<")) {
            if (kind) *kind = CodeKind::Component;
            index.complete("Component", {}, offer);
            return true;
        }
        const auto quote = source.find_last_of("\"'");
        if (quote == source.npos) return false;
        auto head = trim(source.substr(0, quote));
        auto path = source.substr(quote + 1);
        const auto name = field(head);
        auto call = head.rfind("widget(");
        const bool widget = call != head.npos && call &&
                            (head[call - 1] == '.' || head[call - 1] == ':' || head[call - 1] == '>') &&
                            !head.substr(call).contains(')');
        if (path.ends_with('.') && (name == "readFrom" || name == "writeTo")) {
            path.remove_suffix(1);
            auto first = path.find('.');
            if (kind) *kind = first == path.npos ? CodeKind::Component : CodeKind::Field;
            if (first == path.npos) index.complete("Component", {}, offer);
            else index.complete("Component field", path.substr(first + 1), offer);
            return true;
        }
        if (path.ends_with('#') && (widget || name == "attachTo" || name == "readFrom" || name == "writeTo")) {
            if (kind) *kind = CodeKind::Widget;
            index.complete("Widget", path.substr(0, path.size() - 1), offer);
            return true;
        }
        if ((name == "shader" || name == "material") && (path.empty() || path.ends_with('/'))) {
            if (kind) *kind = CodeKind::File;
            index.complete(name == "shader" ? "Shader" : "Material", {}, [&](View file) {
                if (file.starts_with(path)) offer(file.substr(path.size()));
            });
            return true;
        }
        if (!path.empty()) return false;
        if (widget) {
            if (kind) *kind = CodeKind::Reference;
            auto args = head.substr(call + 7);
            args.remove_prefix(std::min(args.size(), args.find_first_not_of(" \r\n\t")));
            if (args.empty()) {
                index.complete("Screen", {}, offer);
                index.local(offer);
            } else if (args.ends_with(',')) {
                auto owner = first(args);
                if (!owner.empty()) index.complete("Widget", owner, offer);
            }
            return true;
        }
        if (name == "attachTo" || name == "readFrom" || name == "writeTo") {
            if (kind) *kind = CodeKind::Screen;
            index.complete("Screen", {}, offer);
            return true;
        }
        if (json && name == "parent") {
            if (kind) *kind = CodeKind::Widget;
            index.local(offer);
            return true;
        }
        if (json && (head.ends_with('{') || head.ends_with(','))) {
            auto parameters = head.rfind("\"parameters\"");
            auto shader = head.rfind("\"shader\"");
            if (parameters == head.npos || shader == head.npos || shader > parameters ||
                head.substr(parameters).contains('}')) return false;
            const auto start = head.find('"', shader + 8);
            if (start == head.npos) return false;
            auto value = head.substr(start + 1);
            if (kind) *kind = CodeKind::Parameter;
            index.complete("Shader parameter", SymbolSource::shaderName(value.substr(0, value.find('"'))), offer);
            return true;
        }
        return false;
    }
};
}
