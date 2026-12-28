#pragma once

#include "CodeBlocks.hpp"
#include "ComponentMembers.hpp"
#include "LspTypes.hpp"
#include "../asset_editor/WidgetParser.hpp"
#include <algorithm>
#include <memory>
#include <ranges>
#include <tuple>
#include <vector>

namespace Editor {
struct SymbolSource {
    using View = std::string_view;
    using Key = std::tuple<View, View, View>;
    struct Hit {
        unsigned begin{}, end{};
        bool definition{};
        View kind;
        std::string name, scope;
        LspRange range;
        Key key() const { return {kind, scope, name}; }
    };
    std::vector<Hit> hits;
    std::size_t size{};
    std::size_t bytes{};
    unsigned revision{};
    bool limited{};
    std::weak_ptr<const std::string> draft;

    static std::string shaderName(View name) {
        if (name.empty() || name.ends_with(".slang") || name.ends_with(".slangh")) return std::string(name);
        return std::string(name) + ".slang";
    }
    static bool accepts(View file) {
        return file.ends_with(".cpp") || file.ends_with(".hpp") || file.ends_with(".h") ||
               file.ends_with(".cc") || file.ends_with(".cxx") || file.ends_with(".lua") ||
               file.ends_with(".slang") || file.ends_with(".slangh") || file.ends_with(".mat") ||
               file.ends_with(".json");
    }
    static bool candidate(View file, View text) {
        if (file.ends_with(".mat") || file.ends_with(".ui.json") ||
            file.ends_with(".slang") || file.ends_with(".slangh")) return true;
        if (file.ends_with(".json"))
            return text.contains("screen\"") || text.contains("component") || text.contains("material\"") ||
                   text.contains("shader\"") || text.contains("attachTo\"") || text.contains("readFrom\"") ||
                   text.contains("writeTo\"");
        if (file.starts_with("src/components/") || text.contains("Component") || text.contains("component"))
            return true;
        if (!text.contains('"') && !text.contains('\'')) return false;
        return text.contains("widget") || text.contains("mount") || text.contains("attach") ||
               text.contains("publish") || text.contains("writeTo") || text.contains("readFrom") ||
               text.contains("shader") || text.contains("material");
    }

  private:
    using Span = Alpha::Engine::Authoring::JsonSource::Span;
    View text_;
    static View literal(View token) {
        if (token.size() < 2 || (token.front() != '"' && token.front() != '\'') ||
            token.front() != token.back() || token.contains('\\')) return {};
        return token.substr(1, token.size() - 2);
    }
    static bool word(char c) {
        return c == '_' || std::isalnum(static_cast<unsigned char>(c)) || static_cast<unsigned char>(c) >= 128;
    }
    void mark(View kind, View token, bool definition = false, View scope = {}, View name = {}) {
        if (token.empty() || token.size() > 1024 || scope.size() > 1024 || token.contains('\n')) return;
        if (bytes >= 8 * 1024 * 1024) {
            limited = true;
            return;
        }
        const auto start = unsigned(token.data() - text_.data());
        hits.push_back({start, start + unsigned(token.size()), definition, kind,
                        std::string(name.empty() ? token : name), std::string(scope), {}});
        bytes += sizeof(Hit) + 128 + hits.back().name.capacity() + hits.back().scope.capacity();
    }
    void address(View value) {
        const auto field = value.find('.');
        auto target = value.substr(0, field);
        auto hash = target.find('#');
        auto screen = target.substr(0, hash);
        mark("Screen", screen);
        if (hash != target.npos && !screen.empty()) mark("Widget", target.substr(hash + 1), false, screen);
        if (field != value.npos) {
            value.remove_prefix(field + 1);
            if (auto end = value.find('.'); end != value.npos) {
                const auto component = value.substr(0, end);
                mark("Component", component);
                mark("Component field", value.substr(end + 1), false, component);
            }
        }
    }
    static bool link(View key) { return key == "attachTo" || key == "readFrom" || key == "writeTo"; }
    void property(View key, View value) {
        if (value.empty()) return;
        if (link(key)) address(value);
        else if (key == "component" || key == "componentType") mark("Component", value);
        else if (key == "shader") mark("Shader", value, false, {}, shaderName(value));
        else if (key == "material" && value.ends_with(".mat")) mark("Material", value);
    }
    template <class Range> View raw(Range range) const {
        return text_.substr(range.begin, range.end - range.begin);
    }
    View keyOf(const Span& field) const {
        auto p = text_.substr(0, field.range.begin).find_last_not_of(": \r\n\t");
        if (p == text_.npos || p < field.key.size() || text_[p] != '"') return {};
        auto key = text_.substr(p - field.key.size(), field.key.size());
        return key == field.key ? key : View{};
    }
    void document(const Span& node, View screen, bool widget, bool component = false) {
        auto shader = literal(raw(node.field("shader").range));
        for (const auto& field : node.children) {
            auto value = literal(raw(field.range));
            property(field.key, value);
            if (field.key == "components") {
                for (const auto& item : field.children) {
                    mark("Component", literal(raw(item.range)));
                    if (!item.key.empty()) mark("Component", keyOf(item));
                    document(item, {}, false, true);
                }
            } else if (component && field.key == "type") mark("Component", value);
            else if (component && field.key == "fields") {
                auto type = literal(raw(node.field("type").range));
                if (!type.empty())
                    for (const auto& member : field.children)
                        mark("Component field", literal(raw(member.field("name").range)), false, type);
            }
            else if (widget && field.key == "id") mark("Widget", value, true, screen);
            else if (widget && field.key == "parent") mark("Widget", value, false, screen);
            else if (field.key == "parameters" && !shader.empty()) {
                for (const auto& item : field.children)
                    mark("Shader parameter", keyOf(item), false, shaderName(shader));
            } else if (widget && field.key == "children") {
                for (const auto& child : field.children) document(child, screen, true);
            } else if (!field.children.empty()) document(field, {}, false);
        }
    }
    void json(View file) {
        Alpha::Json::Value value;
        auto root = Alpha::Engine::Authoring::JsonSource::parse(text_, value);
        if (!root) return;
        auto screen = literal(raw(root->field("screen").range));
        if (file.ends_with(".mat") && !root->children.empty())
            mark("Material", keyOf(root->children.front()), true, {}, file);
        if (file.ends_with(".ui.json") && screen.empty() && !root->field("type").range.end) {
            auto scope = file.substr(file.find_last_of('/') + 1);
            scope.remove_suffix(8);
            for (auto& node : root->children) {
                if (node.key.empty() || node.key.front() == '$' || text_[node.range.begin] != '{') continue;
                mark("Widget", keyOf(node), true, scope);
                document(node, scope, true);
            }
            return;
        }
        mark("Screen", screen, true);
        document(*root, screen.empty() ? file : screen, !screen.empty() || root->field("type").range.end);
    }
    View luaWidgets(const std::string& text, View file) {
        std::vector<WidgetParser::Node> nodes;
        if (!text.contains("mount") || !WidgetParser::parseLua(text, nodes)) return {};
        auto field = [&](const auto& node, View key) {
            auto it = node.fields.find(key);
            return it == node.fields.end() ? View{} : literal(raw(it->second));
        };
        auto screen = field(nodes.front(), "screen");
        mark("Screen", screen, true);
        if (screen.empty()) screen = file;
        for (const auto& node : nodes) mark("Widget", field(node, "id"), true, screen);
        return screen;
    }
    struct Part { unsigned first, length; };
    std::vector<Part> tokens(bool lua) const {
        std::vector<Part> result;
        result.reserve(text_.size() / 6);
        CodeBlocks blocks;
        for (std::size_t at = 0; at < text_.size();) {
            if (std::isspace(static_cast<unsigned char>(text_[at]))) {
                ++at;
                continue;
            }
            auto start = at;
            auto color = blocks.color(text_, lua, 1, at, text_.size());
            if (color == Palette::codeComment) continue;
            if (!color) {
                ++at;
                if (word(text_[start])) {
                    while (at < text_.size() && word(text_[at])) ++at;
                } else if (text_.substr(start, 2) == "::" || text_.substr(start, 2) == "->") ++at;
            }
            result.push_back({unsigned(start), unsigned(at - start)});
        }
        return result;
    }
    void script(View file, bool lua, View local) {
        auto parts = tokens(lua);
        auto view = [&](Part part) { return View(text_.data() + part.first, part.length); };
        auto t = [&](std::size_t n) { return n < parts.size() ? view(parts[n]) : View{}; };
        auto member = [&](std::size_t i) { return t(i) == "." || t(i) == ":" || t(i) == "->"; };
        const bool slang = file.ends_with(".slang") || file.ends_with(".slangh");
        View entry, receiver;
        unsigned depth{}, components{};
        for (std::size_t i = 0; i < parts.size(); ++i) {
            const auto token = view(parts[i]);
            if (slang) {
                if (token == "uniform" && t(i + 3) == ";") mark("Shader parameter", t(i + 2), true, file);
                if ((token == "shade" || token == "main") && t(i + 1) == "(") entry = token;
                continue;
            }
            if (!lua) {
                if (token == "{") {
                    ++depth;
                    if (t(i - 1) == "Components" && (t(i - 2) == "::" || t(i - 2) == "namespace"))
                        components = depth;
                } else if (token == "}" && depth) {
                    if (components == depth) components = 0;
                    --depth;
                } else if ((token == "struct" || token == "class") &&
                           (t(i + 2) == "{" || (t(i + 2) == "final" && t(i + 3) == "{")) &&
                           t(i - 1) != "enum" &&
                           ((components && depth == components) || (!depth && file.starts_with("src/components/")))) {
                    mark("Component", t(i + 1), true);
                    auto body = parts | std::views::drop(i + (t(i + 2) == "{" ? 3 : 4)) | std::views::transform(view);
                    ComponentMembers::each(body, [&](View field) {
                        mark("Component field", field, true, t(i + 1));
                    });
                } else if (t(i - 2) == "Components" && t(i - 1) == "::" && word(token.front()))
                    mark("Component", token);
            }
            if ((token == "getComponent" || token == "addComponent" || token == "removeComponent" ||
                 token == "hasComponent" || token == "component" || token == "componentType")) {
                if (t(i + 1) == "(" && (t(i + 3) == ")" || t(i + 3) == ","))
                    mark("Component", literal(t(i + 2)));
                if (!lua && t(i + 1) == "<" && t(i + 3) == ">") mark("Component", t(i + 2));
            }
            if (t(i + 1) == "=" && (t(i + 3) == "," || t(i + 3) == "}" || t(i + 3) == ";" ||
                                     t(i + 3).empty() || (lua && t(i + 3) != "." && t(i + 3) != "+")))
                property(token, literal(t(i + 2)));
            if (!member(i - 1) || t(i + 1) != "(") continue;
            auto first = literal(t(i + 2));
            auto second = literal(t(i + 4));
            if (token == "publish" && !first.empty() && t(i + 3) == ")") {
                receiver = t(i - 2);
                local = first;
                mark("Screen", first, true);
            } else if (token == "name" && t(i - 2) == receiver && !local.empty() &&
                       t(i + 3) == "," && t(i + 5) == ")") mark("Widget", second, true, local);
            else if (token == "attach" && t(i + 3) == "," && t(i + 5) == ")") address(second);
            else if (token == "widget" && !first.empty()) {
                if (t(i + 3) == ",") {
                    mark("Screen", first);
                    if (t(i + 5) == ")") mark("Widget", second, false, first);
                } else if (t(i + 3) == ")") {
                    if (first.contains('#')) address(first);
                    else mark("Local widget", first, false, local);
                }
            }
        }
        if (slang && !parts.empty()) mark("Shader", entry.empty() ? view(parts.front()) : entry, true, {}, file);
    }

  public:
    void parse(View file, const std::string& text) {
        size = text.size();
        if (!candidate(file, text)) return;
        text_ = text;
        if (file.starts_with("assets/")) file.remove_prefix(7);
        if (file.ends_with(".json") || file.ends_with(".mat")) json(file);
        else {
            const bool lua = file.ends_with(".lua");
            script(file, lua, lua ? luaWidgets(text, file) : View{});
        }
        text_ = {};
        std::ranges::sort(hits, {}, &Hit::begin);
        std::size_t at{};
        LspPosition position;
        auto advance = [&](std::size_t end) {
            auto delta = lspPosition(View(text).substr(at, end - at), end - at);
            position.character = delta.line ? delta.character : position.character + delta.character;
            position.line += delta.line;
            at = end;
            return position;
        };
        for (auto& hit : hits) {
            if (hit.begin < at) {
                hit.kind = {};
                continue;
            }
            hit.range.start = advance(hit.begin);
            hit.range.end = advance(hit.end);
        }
        std::erase_if(hits, [](const auto& hit) { return hit.kind.empty(); });
    }
};
}
