#pragma once
#include "WidgetParser.hpp"
#include "WidgetGeometry.hpp"
#include "WidgetFields.hpp"
#include <Alpha/Engine/WidgetTree.hpp>
#include <Alpha/Engine/Authoring/JsonSource.hpp>
#include <Alpha/Engine/Authoring/LuaTokens.hpp>
#include <charconv>
#include <cmath>
#include <map>

namespace Editor {
class WidgetSource {
    using Range = Authoring::JsonSource::Range;
    std::vector<WidgetParser::Node> nodes_;
    std::string text_;
    Range theme_{};
    struct Sheet {
        Range range{};
        std::string key, base;
        std::vector<std::string> palettes;
        std::map<std::string, std::map<std::string, std::string, std::less<>>, std::less<>> roles;
        void read(const Alpha::Json::Value& data) {
            if (auto* name = data.find("name"); name && name->getIf<std::string>()) base = *name->getIf<std::string>();
            if (auto* list = data.find("palettes"); list && list->getIf<Alpha::Json::Object>())
                for (const auto& [label, value] : *list->getIf<Alpha::Json::Object>()) palettes.push_back(label);
            if (auto* list = data.find("roles"); list && list->getIf<Alpha::Json::Object>())
                for (const auto& [label, fields] : *list->getIf<Alpha::Json::Object>())
                    if (auto* values = fields.getIf<Alpha::Json::Object>())
                        for (const auto& [field, value] : *values)
                            if (auto* color = value.getIf<std::string>()) roles[label][field] = *color;
        }
    } sheet_;
    std::vector<std::string> assets_;
    bool lua_{}, named_{};
    std::map<std::string, int, std::less<>> names_;

    static std::string quote(std::string_view text) {
        return Alpha::Json::Codec{}.serialize(Alpha::Json::Value(text)).value_or("\"\"");
    }
    static bool numeric(std::string_view input, double& out) {
        if (input.empty()) return false;
        auto result = std::from_chars(input.data(), input.data() + input.size(), out);
        return result.ec == std::errc{} && result.ptr == input.data() + input.size() && std::isfinite(out);
    }
    std::string raw(Range r) const { return text_.substr(r.begin, r.end - r.begin); }

  public:
    using Changes = std::map<std::string, std::string>;
    void load(std::string_view text, bool lua, bool named, std::string_view external = {}) {
        nodes_.clear();
        names_.clear();
        text_ = text;
        lua_ = lua;
        named_ = named;
        theme_ = {};
        sheet_ = {};
        if (lua) {
            if (!WidgetParser::parseLua(text_, nodes_)) nodes_.clear();
        } else
            WidgetParser::json(
                text, named, nodes_, names_, [this](int i, auto key) { return value(i, key); },
                [this](auto key) { return index(key); }, theme_, sheet_, external);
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
    int parent(int i) const { return valid(i) ? nodes_[i].parent : -1; }
    bool managed(int i) const {
        const auto owner = parent(i);
        return valid(owner) && (nodes_[owner].kind == "Column" || UI::Arrangement::accepts(nodes_[owner].kind));
    }
    const auto& source() const { return text_; }
    const auto& roles() const { return sheet_.roles; }
    const auto& baseStyle() const { return sheet_.base; }
    void assets(const std::vector<std::string>& paths) { assets_ = paths; }
    const auto& styleAssets() const { return assets_; }
    const auto& styleAsset() const { return sheet_.key; }
    void addPalette(std::string_view key) { sheet_.palettes.emplace_back(key); }
    const auto& palettes() const { return sheet_.palettes; }
    bool inlineStyle() const { return sheet_.range.end && sheet_.key.empty(); }
    Result<std::string> patchAsset(const std::string& key) const {
        if (!named_ || inlineStyle()) return fail("Expected an external style");
        if (key == sheet_.key) return text_;
        auto copy = text_;
        if (key.empty()) {
            if (!sheet_.range.end) return copy;
            auto start = copy.rfind("\"$style\"", sheet_.range.begin);
            if (start == copy.npos) return fail("Invalid sheet reference");
            auto end = copy.find_first_not_of(" \t\r\n", sheet_.range.end);
            if (end != copy.npos && copy[end] == ',') ++end;
            else {
                auto comma = copy.find_last_not_of(" \t\r\n", start - 1);
                if (comma != copy.npos && copy[comma] == ',') start = comma;
            }
            copy.erase(start, end - start);
        } else if (sheet_.range.end)
            copy.replace(sheet_.range.begin, sheet_.range.end - sheet_.range.begin, quote(key));
        else copy.insert(copy.find('{') + 1, "\"$style\": " + quote(key) + ", ");
        return copy;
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
        Range range{};
        if (it != fields.end()) range = it->second;
        else if (!sheet_.roles.empty() && WidgetFields::color(key, true)) {
            auto role = sheet_.roles.find(value(i, "role"));
            if (role != sheet_.roles.end()) {
                auto field = role->second.find(key);
                if (field != role->second.end()) return field->second;
            }
        }
        if (!range.end) return fallback;
        auto s = raw(range);
        if (named_ && s.starts_with('[') && !s.contains('"')) {
            std::erase_if(s, [](char ch) { return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n'; });
            return s;
        }
        if (s.starts_with('"')) {
            auto v = Alpha::Json::Codec{}.parse(s);
            if (v && v->getIf<std::string>()) return *v->getIf<std::string>();
        }
        if (s.starts_with('\'') && s.ends_with('\'')) return s.substr(1, s.size() - 2);
        return s;
    }
    std::string theme() const {
        if (!named_) return value(0, "theme", "Original");
        if (theme_.end) {
            auto parsed = Alpha::Json::Codec{}.parse(raw(theme_));
            if (parsed && parsed->getIf<std::string>()) return *parsed->getIf<std::string>();
        }
        return sheet_.base.empty() ? "Original" : sheet_.base;
    }
    Result<std::string> patchTheme(const std::string& name) const {
        if (!named_) return patch(0, {{"theme", name}});
        auto copy = text_;
        if (theme_.end)
            copy.replace(theme_.begin, theme_.end - theme_.begin, quote(name));
        else {
            auto open = copy.find('{');
            if (open == std::string::npos) return fail("Invalid panel");
            bool empty = copy.find_first_not_of(" \t\n\r", open + 1) == copy.find('}', open + 1);
            copy.insert(open + 1, "\"$theme\": " + quote(name) + (empty ? "" : ", "));
        }
        return copy;
    }
    double number(int i, std::string_view key, double fallback = 0) const {
        double n;
        return numeric(value(i, key), n) ? n : fallback;
    }
    Status validate(int i, std::string_view key, std::string_view input, int axis = -1) const {
        if (!valid(i)) return fail("Generated element. Edit its source.");
        if (WidgetFields::color(key, named_)) {
            std::uint32_t rgba{};
            if (!UI::parseColor(input.data(), input.size(), rgba))
                return fail("Use #RRGGBB or #RRGGBBAA, for example #38a4efff.");
            return {};
        }
        if (WidgetFields::text(key, named_)) {
            if (input.contains('\0')) return fail("Use text without null characters.");
            if (!named_ && !input.empty()) {
                if ((key == "id" || key == "screen") && input.contains('#'))
                    return fail("Use a name without #.");
                if (key == "readFrom" || key == "writeTo") {
                    UI::WidgetLink link;
                    if (!link.parse(1, kind(i).c_str(), key == "writeTo", input))
                        return fail("Use screen#id.Component.field or localField=screen#id.Component.field.");
                }
            }
            if (named_ && key == "sprite" && !input.empty() &&
                (!input.starts_with("ui/") || input.contains("..") || input.contains('\\')))
                return fail("Use a path under ui/ without '..', for example ui/icon.png.");
            if (key == "title" && kind(i) == "Group" && input.size() >= sizeof(UI::Group::title))
                return fail("Group titles must fit in " + std::to_string(sizeof(UI::Group::title) - 1) + " UTF-8 bytes.");
            return {};
        }
        if (WidgetFields::flag(key, named_)) {
            if (input != "true" && input != "false") return fail("Use true or false.");
            return {};
        }
        double n{};
        const bool number = numeric(input, n);
        if (!named_ && key.starts_with("tween")) {
            if (!number || !UI::WidgetTween{}.set(key, n))
                return fail("Use an offset within +/-16384, a duration of 0-65535 ms or a listed option.");
            return {};
        }
        if (named_ && (key == "anchorMin" || key == "anchorMax" || key == "pivot")) {
            if (!number || n < 0 || n > 1) return fail("Use a number from 0 to 1.");
            if (key == "pivot" || axis < 0) return {};
            const bool minimum = key == "anchorMin";
            auto other = value(i, minimum ? "anchorMax" : "anchorMin", minimum ? "[1,1]" : "[0,0]");
            const auto comma = other.find(',');
            if (comma != other.npos && comma > 0 && comma + 1 < other.size()) {
                auto edge = axis == 0 ? other.substr(1, comma - 1) : other.substr(comma + 1, other.size() - comma - 2);
                double limit;
                if (numeric(edge, limit) && (minimum ? n > limit : n < limit))
                    return fail(minimum ? "Anchor min must be between 0 and anchor max (" + edge + ")." :
                                          "Anchor max must be between anchor min (" + edge + ") and 1.");
            }
            return {};
        }
        if (named_ && (key == "fontSize" || key == "titleSize") && (!number || n <= 0 || n > 256))
            return fail("Use a size greater than 0 and at most 256.");
        if (named_ && key == "columns" && (!number || n < 0 || n > 16384 || std::floor(n) != n))
            return fail("Use a whole number from 0 to 16384. Zero selects automatic layout.");
        if (!number || std::abs(n) > (named_ ? 16384 : 1000000))
            return fail(named_ ? "Use a number from -16384 to 16384." : "Use a number from -1000000 to 1000000.");
        if (!named_ && key == "height" && n <= 0) return fail("Use a height greater than 0 and at most 1000000.");
        if (named_ && key == "minCellWidth" && n <= 0) return fail("Use a width greater than 0 and at most 16384.");
        if (named_ && axis < 0 && n < 0 && (key == "gap" || key == "padding" || key == "inset" ||
            key == "thickness" || key == "borderWidth" || key == "headerHeight"))
            return fail("Use a number from 0 to 16384.");
        return {};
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
                    Authoring::LuaSource::Tokens literal{s};
                    if ((s.front() != '"' && s.front() != '\'') || !literal.literal() || !literal.input.empty())
                        return fail("Bound property. Edit in source");
                } else if (!numeric(s, number))
                    return fail("Bound property. Edit in source");
            }
            if (!named_ && v.empty() && (key == "id" || key == "screen" || key == "readFrom" || key == "writeTo")) {
                if (field == n.fields.end()) continue;
                if (changes.size() != 1) return fail("Clear one binding at a time");
                // Remove only an ordinary literal assignment. Never erase script expressions or comments.
                const auto separator = text_.find_last_not_of(" \t\n\r", field->second.begin - 1);
                if (separator == text_.npos || text_[separator] != (lua_ ? '=' : ':'))
                    return fail("Edit the binding in source");
                const auto name = lua_ ? key : quote(key);
                const auto last = text_.find_last_not_of(" \t\n\r", separator - 1);
                if (last == text_.npos || last + 1 < name.size()) return fail("Edit the binding in source");
                auto begin = last + 1 - name.size();
                if (text_.compare(begin, name.size(), name)) return fail("Edit the binding in source");
                auto end = text_.find_first_not_of(" \t\n\r", field->second.end);
                const auto previous = text_.find_last_not_of(" \t\n\r", begin - 1);
                if (end == text_.npos || previous == text_.npos) return fail("Edit the binding in source");
                if (text_[end] == ',' || text_[end] == ';') ++end;
                else if (text_[previous] == ',' || text_[previous] == ';') begin = previous;
                else if (text_[previous] != '{') return fail("Edit the binding in source");
                auto copy = text_;
                copy.erase(begin, end - begin);
                return copy;
            }
            auto encoded = string ? quote(named_ && WidgetFields::color(key, true) && v.size() == 7 ? v + "ff" : v) : v;
            if (named_ && ((key == "padding" && n.kind != "Group" && !UI::Arrangement::accepts(n.kind)) ||
                           key == "position" || key == "sizeDelta" || key == "pivot" || key == "anchorMin" || key == "anchorMax")) {
                if (!encoded.starts_with('[')) encoded = "[" + v + "]";
                auto pair = Alpha::Json::Codec{}.parse(encoded);
                if (!pair || !pair->getIf<Alpha::Json::Array>() ||
                    pair->getIf<Alpha::Json::Array>()->size() != (key == "padding" ? 4u : 2u))
                    return fail(key == "padding" ? "Expected four numeric offsets [L,T,R,B]." : "Expected two coordinates [X,Y].");
            } else if (auto status = validate(i, key, v); !status) return fail(status.error());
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
        return patch(i, WidgetGeometry::calculate(*this, i, dx, dy, dw, dh, width, height));
    }
    int size() const { return int(nodes_.size()); }
    bool canRemove(int from) const {
        if (!valid(from)) return false;
        if (!named_) return from != 0;
        return std::ranges::any_of(names_, [&](const auto& item) {
            return item.second != from && nodes_[item.second].parent < 0;
        }) || nodes_[from].parent >= 0;
    }
    Result<std::string> add(int parent, std::string kind) const {
        if (named_) return addNamed(parent, kind);
        if (!valid(parent)) return fail("Select a container");
        auto& dest = nodes_[parent];
        const bool group = kind == "Group", line = kind == "Separator";
        const bool nested = dest.kind == "Group";
        const bool adaptive = UI::Arrangement::accepts(kind);
        const auto siblings = std::ranges::count(nodes_, parent, &WidgetParser::Node::parent);
        const int x = nested ? 0 : 12;
        const int y = x + int(siblings % (nested ? 3 : 7)) * 31;
        std::string part = lua_ ? kind + "{" : "{\"type\":" + quote(kind) + ",";
        auto field = [&](std::string_view key, std::string value) {
            part += (lua_ ? std::string(key) + "=" : quote(key) + ":") + value + ",";
        };
        if (!UI::Arrangement::accepts(dest.kind) && dest.kind != "Column" && !adaptive) {
            field("x", std::to_string(x));
            field("y", std::to_string(y));
        }
        if (!adaptive) field("width", group ? "240" : line ? "180" : "140");
        field("height", adaptive ? (kind == "Row" ? "42" : "120") : group ? "140" : line ? "10" : "26");
        if (group) {
            field("title", quote(kind));
            field("padding", "8");
        }
        if (WidgetFields::supports(kind, "text")) field("text", quote(kind));
        part.back() = '}';
        if (!lua_) {
            if (!dest.array) part = "\"children\":[" + part + "]";
        }
        auto next = text_.find_first_not_of(" \t\r\n", dest.insert);
        if (next != text_.npos && text_[next] != ']' && text_[next] != '}') part += ", ";
        auto result = text_;
        result.insert(dest.insert, part);
        return result;
    }
    Result<std::string> remove(int from) const {
        if (!canRemove(from)) return fail("Keep at least one root element");
        if (named_) return removeNamed(from);
        auto r = removal(from);
        auto result = text_;
        result.erase(r.begin, r.end - r.begin);
        return result;
    }

  private:
    Result<std::string> addNamed(int parent, const std::string& kind) const {
        if (parent != -1 && !valid(parent)) return fail("Select a parent");
        std::string key = kind;
        for (int n = 2; names_.contains(key); ++n) key = kind + std::to_string(n);
        std::string part = ",\n  " + quote(key) + ": {";
        if (parent >= 0) {
            auto host = std::ranges::find_if(names_, [&](const auto& entry) { return entry.second == parent; });
            if (host == names_.end()) return fail("Unknown parent");
            part += "\"parent\": " + quote(host->first) + ", ";
        }
        if (UI::Arrangement::accepts(kind)) {
            part += R"("anchorMin":[0,0.5], "anchorMax":[1,0.5], "sizeDelta":[0,120], "type":)" + quote(kind);
        } else {
            part += R"("anchorMin":[0.5,0.5], "anchorMax":[0.5,0.5], )";
            if (kind == "Group") part += R"("sizeDelta":[240,140], "type":"Group", "padding":8, "title":)" + quote(key);
            else if (kind == "Separator") part += R"("sizeDelta":[180,10], "type":"Separator", "thickness":1)";
            else part += R"("sizeDelta":[160,40], )";
            if (kind == "Label") part += "\"text\":" + quote(key);
            else if (kind == "Panel") part += R"("color":"#34495eff")";
            else if (kind == "Button")
                part += R"("color":"#4274aaff", "highlighted":"#ddddddff", "pressed":"#aaaaaaff", "text":)" + quote(key);
            else if (kind != "Group" && kind != "Separator") return fail("Unsupported layout element");
        }
        auto result = text_;
        auto end = result.find_last_not_of(" \t\n\r");
        result.insert(result.find_last_not_of(" \t\n\r", end - 1) + 1, part + "}");
        return result;
    }
    Result<std::string> removeNamed(int from) const {
        Alpha::Json::Value doc;
        auto root = Authoring::JsonSource::parse(text_, doc);
        if (!root) return fail("Invalid layout");
        size_t begin = root->range.begin + 1;
        std::string result = text_.substr(0, begin);
        bool kept = false;
        for (const auto& entry : root->children) {
            int node = index(entry.key);
            for (int depth = 0; valid(node) && node != from; ++depth) {
                if (depth >= size()) return fail("Invalid layout hierarchy");
                node = nodes_[node].parent;
            }
            if (node != from) {
                if (kept) result += ',';
                result.append(text_, begin, entry.range.end - begin);
                kept = true;
            }
            begin = text_.find(',', entry.range.end) + 1;
        }
        result.append(text_, root->children.back().range.end);
        return result;
    }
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
