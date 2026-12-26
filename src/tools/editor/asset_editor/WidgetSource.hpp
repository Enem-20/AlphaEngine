#pragma once
#include "../../LuaTokens.hpp"
#include "WidgetFields.hpp"
#include <Alpha/Engine/Authoring/JsonSource.hpp>
#include <charconv>
#include <cmath>
#include <map>

namespace Editor {
class WidgetSource {
    using Range = Authoring::JsonSource::Range;
    using Span = Authoring::JsonSource::Span;
    struct Node {
        Range range{};
        size_t body{}, insert{};
        int parent{-1};
        std::string kind;
        std::map<std::string, Range, std::less<>> fields;
        bool array{};
    };
    std::vector<Node> nodes_;
    std::string text_;
    bool lua_{}, named_{};
    std::map<std::string, int, std::less<>> names_;

    void jsonNode(const Span& span, int parent) {
        int index = int(nodes_.size());
        auto& node = nodes_.emplace_back();
        node.parent = parent;
        node.range = span.range;
        node.body = span.range.begin + 1;
        node.insert = node.body;
        for (auto& part : span.children)
            node.fields[part.key] = part.range;
        if (named_) {
            names_[span.key] = index;
            return;
        }
        node.kind = value(index, "type");
        auto& children = span.field("children");
        if (children.range.end) {
            node.array = true;
            node.insert = children.range.begin + 1;
            for (auto& child : children.children)
                jsonNode(child, index);
        }
    }
    struct Token {
        std::string_view word;
        Range span;
    };
    bool parseLua() {
        ::Lua::Tokens stream{text_};
        std::vector<Token> tokens;
        while (stream.skip() && !stream.input.empty()) {
            const auto begin = text_.size() - stream.input.size();
            const auto first = stream.input.front();
            if (first == '"' || first == '\'' || first == '[') {
                if (!stream.literal()) return false;
            } else if (stream.word().empty())
                stream.input.remove_prefix(1);
            auto end = text_.size() - stream.input.size();
            tokens.push_back({std::string_view(text_).substr(begin, end - begin), {begin, end}});
        }
        auto word = [&](size_t i) { return i < tokens.size() ? tokens[i].word : std::string_view{}; };
        auto parse = [&](auto&& self, size_t& i, int parent, int depth) -> bool {
            if (depth > 32 || word(i + 1) != "{") return false;
            const int index = int(nodes_.size());
            auto& n = nodes_.emplace_back();
            n.kind = word(i);
            n.range.begin = tokens[i].span.begin;
            n.parent = parent;
            n.insert = n.body = tokens[i + 1].span.end;
            i += 2;
            while (i < tokens.size() && word(i) != "}") {
                if (word(i + 1) == "{") {
                    if (!self(self, i, index, depth + 1)) return false;
                } else {
                    if (word(i + 1) != "=" || i + 2 >= tokens.size()) return false;
                    std::string key(word(i));
                    i += 2;
                    auto start = i;
                    int level = 0;
                    while (i < tokens.size()) {
                        auto t = word(i);
                        if (!level && (t == "," || t == ";" || t == "}")) break;
                        if (t == "(" || t == "{" || t == "[" || t == "function" || t == "if" || t == "do" ||
                            t == "repeat")
                            ++level;
                        if (t == ")" || t == "}" || t == "]" || t == "end" || t == "until") --level;
                        if (level < 0) return false;
                        ++i;
                    }
                    if (i == start ||
                        !nodes_[index]
                             .fields.emplace(key, Range{tokens[start].span.begin, tokens[i - 1].span.end})
                             .second)
                        return false;
                }
                if (word(i) == "," || word(i) == ";")
                    ++i;
                else if (word(i) != "}")
                    return false;
            }
            if (i >= tokens.size()) return false;
            nodes_[index].range.end = tokens[i++].span.end;
            return true;
        };
        for (size_t i = 0; i + 4 < tokens.size(); ++i) {
            if (word(i) == "ui" && word(i + 1) == ":" && word(i + 2) == "mount" && word(i + 3) == "(") {
                if (!nodes_.empty()) return false;
                i += 4;
                if (!parse(parse, i, -1, 0) || word(i) != ")") return false;
            }
        }
        return !nodes_.empty();
    }
    static std::string quote(std::string_view text) {
        return Alpha::Json::Codec{}.serialize(Alpha::Json::Value(text)).value_or("\"\"");
    }
    static bool numeric(std::string_view input, double& out) {
        if (input.empty()) return false;
        auto result = std::from_chars(input.data(), input.data() + input.size(), out);
        return result.ec == std::errc{} && result.ptr == input.data() + input.size() && std::isfinite(out);
    }
    std::string raw(Range r) const { return text_.substr(r.begin, r.end - r.begin); }
    static std::string scalar(double n) {
        char buf[48];
        return {buf, std::to_chars(buf, buf + sizeof(buf), n, std::chars_format::general, 7).ptr};
    }

  public:
    using Changes = std::map<std::string, std::string>;
    void load(std::string_view text, bool lua, bool named) {
        nodes_.clear();
        names_.clear();
        text_ = text;
        lua_ = lua;
        named_ = named;
        if (lua) {
            if (!parseLua()) nodes_.clear();
            return;
        }
        Alpha::Json::Value doc;
        auto root = Authoring::JsonSource::parse(text, doc);
        if (!root) return;
        if (!named)
            jsonNode(*root, -1);
        else {
            for (const auto& part : root->children)
                if (part.key != "$pixelScale") jsonNode(part, -1);
            for (auto& [key, id] : names_)
                nodes_[id].parent = index(value(id, "parent"));
        }
    }
    bool matches(const auto& page) const {
        if (!lua_) return true;
        if (nodes_.empty() || page.items().size() != nodes_.size()) return false;
        for (const auto& item : page.items()) {
            int i = page.ordinal(item.id);
            if (!valid(i) || nodes_[i].parent != (item.parent ? page.ordinal(item.parent) : -1)) return false;
            const auto& type = nodes_[i].kind;
            if (item.canvas) {
                if (i || (type != "Column" && type != "Canvas")) return false;
            } else if (!item.components.contains(type == "Text" ? "Label" : type == "Image" ? "Icon" : type))
                return false;
        }
        return true;
    }
    bool named() const { return named_; }
    int index(std::string_view key) const {
        auto found = names_.find(key);
        return found == names_.end() ? -1 : found->second;
    }
    bool valid(int i) const { return i >= 0 && i < int(nodes_.size()); }
    std::string kind(int i) const { return valid(i) ? nodes_[i].kind : ""; }
    std::string value(int i, std::string_view key, std::string fallback = {}) const {
        if (!valid(i)) return fallback;
        auto& fields = nodes_[i].fields;
        auto it = fields.find(key);
        if (it == fields.end()) return fallback;
        auto s = raw(it->second);
        if (s.starts_with('"')) {
            auto v = Alpha::Json::Codec{}.parse(s);
            if (v && v->getIf<std::string>()) return *v->getIf<std::string>();
        }
        if (s.starts_with('\'') && s.ends_with('\'')) return s.substr(1, s.size() - 2);
        return s;
    }
    double number(int i, std::string_view key, double fallback = 0) const {
        double n;
        return numeric(value(i, key), n) ? n : fallback;
    }
    Result<std::string> patch(int i, const Changes& changes) const {
        if (!valid(i)) return fail("Edit generated UI in source");
        auto& n = nodes_[i];
        std::vector<std::pair<Range, std::string>> edits;
        std::string add;
        for (auto& [key, v] : changes) {
            auto field = n.fields.find(key);
            const bool flag = WidgetFields::flag(key, named_);
            const bool string = WidgetFields::text(key, named_);
            if (lua_ && field != n.fields.end()) {
                auto s = raw(field->second);
                double number;
                if (flag) {
                    if (s != "true" && s != "false") return fail("Bound property. Edit in source");
                } else if (string) {
                    ::Lua::Tokens literal{s};
                    if ((s.front() != '"' && s.front() != '\'') || !literal.literal() || !literal.input.empty())
                        return fail("Bound property. Edit in source");
                } else if (!numeric(s, number))
                    return fail("Bound property. Edit in source");
            }
            auto encoded = string ? quote(v) : v;
            if (flag) {
                if (v != "true" && v != "false") return fail("Use true or false");
            } else if (!string) {
                double number;
                if (named_ && (key == "padding" || key == "position" || key == "sizeDelta" || key == "pivot" ||
                               key == "anchorMin" || key == "anchorMax")) {
                    if (!encoded.starts_with('[')) encoded = "[" + v + "]";
                    auto pair = Alpha::Json::Codec{}.parse(encoded);
                    if (!pair || !pair->getIf<Alpha::Json::Array>() ||
                        pair->getIf<Alpha::Json::Array>()->size() != (key == "padding" ? 4u : 2u))
                        return fail(key == "padding" ? "Expected four offsets" : "Expected two coordinates");
                } else if (!numeric(v, number) || std::abs(number) > 1000000)
                    return fail("Invalid number");
            }
            if (field != n.fields.end())
                edits.emplace_back(field->second, encoded);
            else {
                if (!add.empty()) add += ", ";
                add += (lua_ ? key + "=" : quote(key) + ": ") + encoded;
            }
        }
        auto result = text_;
        std::ranges::sort(edits, std::greater{}, [](const auto& e) { return e.first.begin; });
        for (auto& [r, s] : edits)
            result.replace(r.begin, r.end - r.begin, s);
        if (!add.empty()) {
            if (text_.at(text_.find_first_not_of(" \n\r\t", n.body)) != '}') add += ", ";
            result.insert(n.body, add);
        }
        return result;
    }
    Result<std::string> geometry(int i, float dx, float dy, float dw, float dh, float width,
                                 float height) const {
        Changes change;
        if (named_) {
            auto pair = [&](const char* key, double a, double b) {
                auto input = Alpha::Json::Codec{}.parse(value(i, key));
                if (input)
                    if (auto* list = input->getIf<Alpha::Json::Array>(); list && list->size() == 2) {
                        auto read = [](auto& v) {
                            return std::visit(
                                [](auto& x) -> double {
                                    if constexpr (std::is_arithmetic_v<std::remove_cvref_t<decltype(x)>>)
                                        return x;
                                    return 0;
                                },
                                v.data);
                        };
                        a = read((*list)[0]);
                        b = read((*list)[1]);
                    }
                return std::pair{a, b};
            };
            auto [x, y] = pair("position", 0, 0);
            auto [px, py] = pair("pivot", .5, .5);
            auto [w, h] = pair("sizeDelta", 0, 0);
            change["position"] = scalar(x + dx + dw * px) + "," + scalar(y - dy - dh * (1 - py));
            if (dw || dh) change["sizeDelta"] = scalar(w + dw) + "," + scalar(h + dh);
        } else {
            if (dx || dw) change["x"] = scalar(number(i, "x") + dx + dw * number(i, "pivotX"));
            if (dy || dh) change["y"] = scalar(number(i, "y") + dy + dh * number(i, "pivotY"));
            if (dw) change["width"] = scalar(number(i, "width", width) + dw);
            if (dh) change["height"] = scalar(number(i, "height", height) + dh);
        }
        return patch(i, change);
    }
    Result<std::string> add(int parent, std::string kind) const {
        if (!valid(parent) || named_) return fail("Select a container");
        auto& dest = nodes_[parent];
        int y = 12 + int((nodes_.size() - 1) % 7) * 31;
        bool caption = kind == "Button" || kind == "Label";
        std::string part;
        if (lua_)
            part = kind + "{x=12,y=" + std::to_string(y) + ",width=140,height=26" +
                   (caption ? ",text=" + quote(kind) : "") + "}";
        else {
            part = "{\"type\":" + quote(kind) + ",\"x\":12,\"y\":" + std::to_string(y) +
                   ",\"width\":140,\"height\":26" + (caption ? ",\"text\":" + quote(kind) : "") + "}";
            if (!dest.array) part = "\"children\":[" + part + "]";
        }
        auto next = text_.find_first_not_of(" \t\r\n", dest.insert);
        if (next != text_.npos && text_[next] != ']' && text_[next] != '}') part += ", ";
        auto result = text_;
        result.insert(dest.insert, part);
        return result;
    }
    Result<std::string> remove(int from) const {
        if (!valid(from) || !from || named_) return fail("Cannot delete root");
        auto r = removal(from);
        auto result = text_;
        result.erase(r.begin, r.end - r.begin);
        return result;
    }

  private:
    Range removal(int from) const {
        auto r = nodes_[from].range;
        size_t end = text_.find_first_not_of(" \t\n\r", r.end);
        if (end != text_.npos && (text_[end] == ',' || text_[end] == ';'))
            r.end = end + 1;
        else {
            auto prev = text_.find_last_not_of(" \t\n\r", r.begin - 1);
            if (prev != text_.npos && (text_[prev] == ',' || text_[prev] == ';')) r.begin = prev;
        }
        return r;
    }

  public:
    Result<std::string> move(int from, int to, bool before, std::string_view target = {}) const {
        if (!valid(from) || !valid(to) || from == to) return fail("Invalid drop");
        int parent = before ? nodes_[to].parent : to;
        int left = int(nodes_.size());
        for (int p = parent; p >= 0; p = nodes_[p].parent)
            if (!left-- || p == from) return fail("Cannot create a parent cycle");
        if (named_) {
            if (before) return fail("Named layouts use the game's draw order");
            return patch(from, {{"parent", std::string(target)}});
        }
        if (parent < 0 || !from) return fail("Canvas must stay at the root");
        auto& dest = nodes_[parent];
        auto r = removal(from);
        std::string part = raw(nodes_[from].range);
        auto pos = before ? nodes_[to].range.begin : dest.insert;
        if (pos >= r.begin && pos <= r.end) return text_;
        std::string result = text_;
        result.erase(r.begin, r.end - r.begin);
        if (pos > r.end) pos -= r.end - r.begin;
        auto next = result.find_first_not_of(" \t\r\n", pos);
        if (!lua_ && !dest.array) part = "\"children\":[" + part + "]";
        if (next != result.npos && result[next] != ']' && result[next] != '}') part += ", ";
        result.insert(pos, part);
        return result;
    }
};
}
