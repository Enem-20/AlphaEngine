#include <Alpha/Engine/Authoring/EditorLayoutSource.hpp>
#include "CanvasTemplates.hpp"
#include <charconv>
#include <Alpha/Contracts/IO.hpp>
#include <set>

namespace {
using namespace Alpha::Json;
using View = std::string_view;

class HeaderReader {
    View source_;
    void skip() { source_.remove_prefix(std::min(source_.size(), source_.find_first_not_of(" \t\r\n"))); }
    bool take(View token) {
        skip();
        if (!source_.starts_with(token)) return false;
        source_.remove_prefix(token.size());
        return true;
    }
    bool identifier(View& name) {
        skip();
        auto n = source_.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789");
        if (!n || n == View::npos || (source_[0] >= '0' && source_[0] <= '9')) return false;
        name = source_.substr(0, n);
        source_.remove_prefix(n);
        return true;
    }
    bool done() {
        skip();
        return source_.empty();
    }
    bool number(unsigned& out) {
        skip();
        auto result = std::from_chars(source_.data(), source_.data()+source_.size(), out);
        if (result.ec != std::errc{}) return false;
        source_.remove_prefix(result.ptr - source_.data());
        return true;
    }
    bool string(std::string& out) {
        if (!take("\"")) return false;
        while (!source_.empty()) {
            char c = source_.front();
            source_.remove_prefix(1);
            if (c == '"') return true;
            if (c == '\\') {
                if (source_.empty()) return false;
                c = source_.front();
                source_.remove_prefix(1);
                if (c == 'x') {
                    if (source_.size() < 2) return false;
                    unsigned byte{};
                    auto end = source_.data()+2;
                    auto parsed = std::from_chars(source_.data(), end, byte, 16);
                    if (parsed.ptr != end || parsed.ec != std::errc{} || !byte) return false;
                    source_.remove_prefix(2);
                    c = static_cast<char>(byte);
                } else if (c == 'n') c = '\n';
                else if (c == 'r') c = '\r';
                else if (c == 't') c = '\t';
                else if (c != '\\' && c != '"') return false;
            }
            out += c;
        }
        return false;
    }
    bool literal(Value& out, unsigned depth = 0) {
        if (depth > 100) return false;
        if (take("Object")) {
            if (!take("{")) return false;
            Object object;
            while (!take("}")) {
                std::string key;
                Value value;
                if (!take("{") || !string(key) || !take(",") || !literal(value, depth+1) ||
                    !take("}") || !object.emplace(key, std::move(value)).second) return false;
                if (!take(",")) {
                    if (!take("}")) return false;
                    break;
                }
            }
            out = std::move(object);
        } else if (take("Array")) {
            if (!take("{")) return false;
            Array array;
            while (!take("}")) {
                if (!literal(array.emplace_back(), depth+1)) return false;
                if (!take(",")) {
                    if (!take("}")) return false;
                    break;
                }
            }
            out = std::move(array);
        } else if (source_.starts_with('"')) {
            std::string s;
            if (!string(s)) return false;
            out = std::move(s);
        } else {
            auto n = source_.find_first_of(",}) \r\n\t");
            if (n == View::npos || n == 0) return false;
            auto value = Codec{}.parse(source_.substr(0,n));
            if (!value) return false;
            out = std::move(*value);
            source_.remove_prefix(n);
        }
        return true;
    }
    bool match(View& layout, View end, auto&& read) {
        while (!layout.empty()) {
            auto eol = layout.find_first_of("@\r\n");
            auto part = layout.substr(0, eol);
            layout.remove_prefix(part.size());
            auto first = part.find_first_not_of(" \t");
            if (first != View::npos && !take(part.substr(first))) return false;
            if (layout.empty()) break;
            if (layout.front() != '@') {
                layout.remove_prefix(1);
                continue;
            }
            auto close = layout.find('@', 1);
            if (close == View::npos) return false;
            auto tag = layout.substr(1, close - 1);
            layout.remove_prefix(close + 1);
            if (tag == end) return true;
            if (!read(tag)) return false;
        }
        return end.empty();
    }
    bool pattern(View& layout, View end, View& name, unsigned count = 0) {
        return match(layout, end, [&](View tag) {
            if (tag == "name") {
                if (name.empty() ? !identifier(name) : !take(name)) return false;
            } else if (tag == "count") {
                unsigned limit{};
                if (!number(limit) || limit != count) return false;
            } else return false;
            return true;
        }) && (!end.empty() || done());
    }
    bool starts(View syntax) {
        skip();
        return source_.starts_with(syntax.substr(0, syntax.find('@')));
    }
    bool statement(View syntax, auto&& read) {
        return match(syntax, {}, read);
    }
    bool identifierString(std::string& value) {
        View token;
        if (!identifier(token)) return false;
        value = token;
        return true;
    }
    bool widgets(Value& document) {
        auto layout = CanvasTemplates::widgets;
        View name;
        if (!pattern(layout, "code", name)) return false;
        std::vector<Object> nodes(1);
        std::vector<unsigned> parents{0};
        std::vector<bool> scoped{false};
        std::string theme;
        while (starts(CanvasTemplates::WidgetNode)) {
            const unsigned id = unsigned(nodes.size());
            unsigned parent{};
            std::string type;
            auto index = [&] {
                unsigned actual{};
                return number(actual) && actual == id;
            };
            if (!statement(CanvasTemplates::WidgetNode, [&](View tag) {
                if (tag == "index") return index();
                if (tag == "type") return identifierString(type);
                if (tag == "parent") return (id == 1 || take("n")) && number(parent) && parent < id && (parent || id == 1);
                return false;
            })) return false;
            parents.push_back(parent);
            auto& node = nodes.emplace_back();
            node["type"] = type;
            while (starts(CanvasTemplates::WidgetField)) {
                std::string kind, key;
                Value value;
                if (!statement(CanvasTemplates::WidgetField, [&](View tag) {
                    if (tag == "index") return index();
                    if (tag == "type") return identifierString(kind) && kind == type;
                    if (tag == "key") return identifierString(key);
                    if (tag == "value") return literal(value);
                    return false;
                }) || !node.emplace(key,std::move(value)).second) return false;
            }
            const bool branch = starts(CanvasTemplates::WidgetScopedStyle);
            if (scoped[parent] && !branch) return false;
            scoped.push_back(branch);
            if (branch || starts(CanvasTemplates::WidgetStyle)) {
                std::string local, inherited, scope;
                if (!statement(branch ? CanvasTemplates::WidgetScopedStyle : CanvasTemplates::WidgetStyle, [&](View tag) {
                    if (tag == "index") return index();
                    if (tag == "style_parent") return !scoped[parent] || take("s" + std::to_string(parent));
                    if (tag == "style_scope") return string(scope);
                    if (tag == "screen_theme") return identifierString(inherited);
                    return tag == "local_style" && identifierString(local);
                })) return false;
                if (id == 1) {
                    theme = inherited;
                    if (theme != "Original") node["theme"] = theme;
                } else if (inherited != (theme.empty() ? "Original" : theme)) return false;
                if (local != "Inherit") node["style"] = local;
                if (!scope.empty()) node["scope"] = scope;
            }
        }
        if (nodes.size() < 2 || !pattern(layout, "names", name, unsigned(nodes.size()-1))) return false;
        std::set<std::string> names;
        while (starts(CanvasTemplates::WidgetId)) {
            std::string token;
            unsigned id{};
            if (!statement(CanvasTemplates::WidgetId, [&](View tag) {
                if (tag == "value") return string(token) && !token.empty() && names.insert(token).second;
                return tag == "index" && number(id) && id && id < nodes.size();
            }) || !nodes[id].emplace("id",token).second) return false;
        }
        if (!pattern(layout, {}, name)) return false;
        std::vector<Array> children(nodes.size());
        for (auto i=nodes.size()-1; i>0; --i) {
            if (!children[i].empty()) {
                std::reverse(children[i].begin(), children[i].end());
                nodes[i]["children"] = std::move(children[i]);
            }
            children[parents[i]].emplace_back(std::move(nodes[i]));
        }
        document = std::move(children[0].front());
        return true;
    }
public:
    explicit HeaderReader(View source) : source_(source) {}
    bool parse(Value& document) {
        View name;
        const auto original = source_;
        auto layout = CanvasTemplates::editor;
        if (pattern(layout, "initializer", name))
            return literal(document) && pattern(layout, {}, name);
        source_ = original;
        return widgets(document);
    }
};
}

int canvas(std::string_view mode, const char* path) {
    Alpha::IO::InputFile input(path, Alpha::IO::binary);
    if (!input) return 1;
    const std::string data = input.rest();
    Value document;
    if (std::string_view(path).ends_with(".json")) {
        auto parsed = Codec{}.parse(data);
        if (!parsed) {
            Alpha::IO::err() << parsed.error() << '\n';
            return 1;
        }
        document = std::move(*parsed);
    } else if (!HeaderReader(data).parse(document)) {
        Alpha::IO::err() << "Unsupported C++ UI logic or format. Only generated headers with literal properties can be converted: " << path << '\n';
        return 1;
    }
    auto result = mode == "canvas-read" ? Codec{}.serialize(document)
                                        : Alpha::Engine::Authoring::EditorLayoutSource::compile(document);
    if (!result) {
        Alpha::IO::err() << result.error() << '\n';
        return 1;
    }
    Alpha::IO::out() << *result;
    return Alpha::IO::out() ? 0 : 1;
}
