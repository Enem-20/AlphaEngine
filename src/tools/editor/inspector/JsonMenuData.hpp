#pragma once

#include <Alpha/Engine/Authoring/JsonSource.hpp>
#include "CodeDocument.hpp"

namespace Editor {
using Alpha::Engine::Authoring::JsonSource;
class JsonMenuData {
    using Value = Alpha::Json::Value;
    using Array = Alpha::Json::Array;
    using Object = Alpha::Json::Object;
    static std::string string(const Value& value, std::string_view key) {
        auto* field = value.find(key);
        auto* text = field ? field->getIf<std::string>() : nullptr;
        return text ? *text : std::string{};
    }

  public:
    enum class Kind { Group, String, Number, Boolean, Null };
    enum class Choices { None, Characters, Nodes, Next, Actions };
    struct Item {
        JsonSource::Range range;
        int parent, end, depth;
        std::string key, title, text;
        Kind kind{};
        Choices choices{};
        bool open{};
    };
    std::vector<Item> items;
    std::vector<std::string> characters, nodes, actions;
    std::string error;

  private:
    bool dialogue_{};
    void append(const Value& value, const JsonSource::Span& span, std::string_view source, int parent,
                int index, int depth) {
        auto* array = value.getIf<Array>();
        auto* object = value.getIf<Object>();
        const auto& key = span.key;
        bool numbered = parent >= 0 && source[items[parent].range.begin] == '[';
        std::string owner;
        if (dialogue_ && parent >= 0) owner = items[parent].key;
        auto title = key;
        if (numbered) {
            title = std::to_string(index + 1);
            if (owner == "options") title = "Reply " + title;
            if (owner == "sentences") title = "Line " + title;
            auto name = string(value, "name");
            if (name.empty()) name = string(value, "id");
            if (!name.empty() && owner != "options") title += "   " + name;
        } else if (title.empty()) {
            title = depth < 0 ? "Document" : "Value";
        }
        if (dialogue_ && parent >= 0 && items[parent].parent >= 0) {
            const auto& container = items[items[parent].parent].key;
            if (container == "nodes") {
                if (key == "characterId") title = "Speaker";
                if (key == "entry") title = "Entry point";
                if (key == "sentences") title = "Lines";
                if (key == "options") title = "Replies";
                if (key == "nextId") title = "Next node";
                if (key == "id") title = "Node ID";
            } else if (container == "options") {
                if (key == "id") title = "Next node";
                if (key == "alternate") title = "Alternate";
                if (key == "text") title = "Text";
                if (key == "action") title = "Action";
            }
        }
        const int i = int(items.size());
        auto& item = items.emplace_back(Item{span.range, parent, i + 1, depth, key, std::move(title), {}});
        if (object || array) {
            item.open = depth < 0 || (depth == 0 && (index == 0 || key == "nodes")) ||
                        (numbered && (index == 0 || owner == "options")) || key == "options" ||
                        key == "sentences";
            if (owner == "nodes") nodes.push_back(string(value, "id"));
            if (owner == "characters") characters.push_back(string(value, "id"));
            int n = 0;
            for (auto& child : span.children) {
                auto* member =
                    array ? (n < int(array->size()) ? &(*array)[n] : nullptr) : value.find(child.key);
                if (!member) {
                    error = "Unable to locate JSON field";
                    return;
                }
                append(*member, child, source, i, n++, depth + 1);
            }
            items[i].end = int(items.size());
            items[i].text = std::to_string(n);
            return;
        }
        if (auto* s = value.getIf<std::string>()) {
            item.kind = Kind::String;
            item.text = *s;
        } else {
            item.kind = value.getIf<bool>()             ? Kind::Boolean
                        : value.getIf<std::nullptr_t>() ? Kind::Null
                                                        : Kind::Number;
            item.text = source.substr(span.range.begin, span.range.end - span.range.begin);
        }
        if (dialogue_ && parent >= 0 && items[parent].parent >= 0) {
            const auto& container = items[items[parent].parent].key;
            if (container == "nodes" && key == "characterId") item.choices = Choices::Characters;
            if (container == "nodes" && key == "nextId") item.choices = Choices::Next;
            if (container == "options" && (key == "id" || key == "alternate")) item.choices = Choices::Nodes;
            if (container == "options" && key == "action") {
                item.choices = Choices::Actions;
                if (std::ranges::find(actions, item.text) == actions.end()) actions.push_back(item.text);
            }
        }
    }

  public:
    void load(const std::string& source, bool keep) {
        auto prior = std::move(items);
        *this = {};
        Value value;
        auto span = JsonSource::parse(source, value);
        if (!span) {
            error = span.error();
            return;
        }
        dialogue_ = value.find("nodes") && value.find("characters");
        append(value, *span, source, -1, 0, span->children.empty() ? 0 : -1);
        if (keep)
            for (unsigned i = 0; i < items.size() && i < prior.size(); ++i)
                if (items[i].kind == Kind::Group && prior[i].kind == Kind::Group &&
                    prior[i].key == items[i].key)
                    items[i].open = prior[i].open;
    }
    const std::vector<std::string>& choices(const Item& item) const {
        switch (item.choices) {
        case Choices::Characters:
            return characters;
        case Choices::Nodes:
        case Choices::Next:
            return nodes;
        case Choices::Actions:
            return actions;
        default:
            static const std::vector<std::string> empty;
            return empty;
        }
    }
    int reveal(std::size_t pos) {
        int found = -1;
        for (int i = 0; i < int(items.size()); ++i) {
            if (items[i].range.begin > pos) break;
            if (items[i].range.contains(pos)) found = i;
        }
        if (found >= 0)
            for (int i = items[found].parent; i >= 0; i = items[i].parent)
                items[i].open = true;
        return found;
    }
    static Status assign(CodeDocument& doc, const Item& item, std::string text, bool clear = false) {
        if (item.kind == Kind::Group) return fail("Select a value");
        if (clear)
            text = "null";
        else if (item.kind == Kind::String || item.choices == Choices::Next) {
            auto encoded = Alpha::Json::Codec{}.serialize(Value(text));
            if (!encoded) return fail(encoded.error());
            text = std::move(*encoded);
        } else {
            auto parsed = Alpha::Json::Codec{}.parse(text);
            if (!parsed) return fail(item.kind == Kind::Number ? "Enter a number" : "Enter a JSON value");
            if (item.kind == Kind::Number && !parsed->getIf<double>() && !parsed->getIf<std::int64_t>() &&
                !parsed->getIf<std::uint64_t>())
                return fail("Enter a number");
            if (item.kind == Kind::Boolean && !parsed->getIf<bool>()) return fail("Expected true or false");
        }
        doc.move(item.range.begin);
        doc.move(item.range.end, true);
        doc.replace(std::move(text));
        doc.move(item.range.begin);
        return {};
    }
};
}
