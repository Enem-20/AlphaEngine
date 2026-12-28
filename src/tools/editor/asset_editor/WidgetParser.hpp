#pragma once
#include <Alpha/Engine/Authoring/LuaTokens.hpp>
#include <Alpha/Engine/Authoring/JsonSource.hpp>
#include <charconv>
#include <cmath>
#include <map>

namespace Editor {
struct WidgetParser {
    using Range = Alpha::Engine::Authoring::JsonSource::Range;
    using Span = Alpha::Engine::Authoring::JsonSource::Span;
    struct Node {
        Range range{};
        size_t body{}, insert{};
        int parent{-1};
        std::string kind;
        std::map<std::string, Range, std::less<>> fields;
        bool array{};
    };
    static void jsonNode(const Span& span, int parent, auto& nodes_, bool named_, auto& names_, auto& value) {
        int index = int(nodes_.size());
        auto& node = nodes_.emplace_back();
        node.parent = parent;
        node.range = span.range;
        node.body = span.range.begin + 1;
        node.insert = node.body;
        for (auto& part : span.children)
            node.fields[part.key] = part.range;
        node.kind = value(index, "type");
        if (named_) {
            names_[span.key] = index;
            return;
        }
        auto& children = span.field("children");
        if (children.range.end) {
            node.array = true;
            node.insert = children.range.begin + 1;
            for (auto& child : children.children)
                jsonNode(child, index, nodes_, named_, names_, value);
        }
    }
    struct Token {
        std::string_view word;
        Range span;
    };
    static bool parseLua(const std::string& text_, auto& nodes_) {
        Alpha::Engine::Authoring::LuaSource::Tokens stream{text_};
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
                    std::string key(word(i));
                    if (key == "[" && word(i + 2) == "]") {
                        const auto literal = word(i + 1);
                        if (literal.size() < 3 || (literal.front() != '"' && literal.front() != '\'')) return false;
                        key = literal.substr(1, literal.size() - 2);
                        i += 2;
                    }
                    if (word(i + 1) != "=" || i + 2 >= tokens.size()) return false;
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
    static void json(std::string_view text, bool named, auto& nodes_, auto& names_, auto value, auto index, Range& theme, auto& sheetInfo, std::string_view external) {
        Alpha::Json::Value doc;
        auto root = Alpha::Engine::Authoring::JsonSource::parse(text, doc);
        if (!root) return;
        if (!named)
            jsonNode(*root, -1, nodes_, named, names_, value);
        else {
            theme = root->field("$theme").range;
            const auto& sheet = root->field("$style");
            sheetInfo.range = sheet.range;
            if (const auto* data = doc.find("$style")) {
                if (const auto* ref = data->getIf<std::string>()) {
                    sheetInfo.key = *ref;
                    auto asset = Alpha::Json::Codec{}.parse(external);
                    if (asset) sheetInfo.read(*asset);
                } else sheetInfo.read(*data);
            }
            for (const auto& part : root->children)
                if (part.key != "$pixelScale" && part.key != "$theme" && part.key != "$style") jsonNode(part, -1, nodes_, named, names_, value);
            for (auto& [key, id] : names_)
                nodes_[id].parent = index(value(id, "parent"));
        }
    }
};
}
