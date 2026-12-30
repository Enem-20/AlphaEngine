#pragma once

#include "JsonSource.hpp"
#include "DialogueProfile.hpp"
#include <algorithm>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace Alpha::Engine::Authoring {
template<class Replace>
struct TextEdit {
    const std::string& text;
    Replace splice;
};

class DialogueGraphData {
    using Json = Alpha::Json::Codec;
    using Array = Alpha::Json::Array;
    using Object = Alpha::Json::Object;
    using Value = Alpha::Json::Value;

  public:
    using Range = JsonSource::Range;
    using Span = JsonSource::Span;
    struct Label {
        std::string text;
        Range range;
    };
    struct Output {
        Label label;
        std::string target, alternate, action;
        Range range;
        bool automatic{};
    };
    struct Node {
        Label name;
        std::string speaker;
        std::vector<Label> lines;
        std::vector<Output> outputs;
        Range range, choices;
        bool entry{};
    };
    std::vector<Node> nodes;
    std::map<std::string, int, std::less<>> ids;
    std::vector<int> roots;
    std::string error;
    DialogueProfile profile;
    unsigned broken{};
    std::vector<std::string> actions;

  private:
    static std::string text(const Value* value) {
        auto* s = value ? value->getIf<std::string>() : nullptr;
        return s ? *s : std::string{};
    }
    static Label label(const Value* value, const Span& span) {
        auto range = span.range;
        if (range.end >= range.begin + 2) {
            ++range.begin;
            --range.end;
        }
        return {text(value), range};
    }
    bool reject(std::string message) {
        error = std::move(message);
        nodes.clear();
        return false;
    }

  public:
    bool load(std::string_view source, DialogueProfile rules = {}) {
        *this = {};
        profile = std::move(rules);
        actions = profile.actions;
        Value doc;
        auto spans = JsonSource::parse(source, doc);
        if (!spans) return reject(spans.error());
        auto* field = doc.find("nodes");
        auto* array = field ? field->getIf<Array>() : nullptr;
        if (!array || array->empty()) return reject("Expected a non-empty nodes array");
        const auto& list = spans->field("nodes");
        if (list.children.size() != array->size()) return reject("Cannot locate nodes");

        for (auto& item : *array) {
            const auto& span = list.children[nodes.size()];
            auto& node = nodes.emplace_back();
            node.range = span.range;
            node.name = label(item.find("id"), span.field("id"));
            if (node.name.text.empty() || !ids.emplace(node.name.text, int(nodes.size()) - 1).second)
                return reject("Missing or duplicate node id");
            node.speaker = text(item.find("characterId"));
            if (auto* flag = item.find("entry")) {
                if (flag->getIf<bool>()) node.entry = *flag->getIf<bool>();
            }
            auto* lines = item.find("sentences");
            auto* options = item.find("options");
            auto& sentences = span.field("sentences").children;
            auto& choices = span.field("options");
            node.choices = choices.range;
            if (!lines || !lines->getIf<Array>() || sentences.size() != lines->getIf<Array>()->size() ||
                !options || !options->getIf<Array>() ||
                choices.children.size() != options->getIf<Array>()->size())
                return reject("Expected sentences and options in " + node.name.text);
            for (auto& line : *lines->getIf<Array>()) {
                if (!line.getIf<std::string>()) return reject("Expected a text sentence");
                node.lines.push_back(label(&line, sentences[node.lines.size()]));
            }
            for (auto& choice : *options->getIf<Array>()) {
                auto& location = choices.children[node.outputs.size()];
                auto* prompt = choice.find("text");
                if (!prompt || !prompt->getIf<std::string>()) return reject("Expected an option text");
                auto action = text(choice.find("action"));
                if (profile.actions.empty() && !action.empty() && std::ranges::find(actions, action) == actions.end())
                    actions.push_back(action);
                node.outputs.push_back({label(prompt, location.field("text")), text(choice.find("id")),
                                        text(choice.find("alternate")), action, location.range});
            }
            if (node.outputs.empty() && item.find("nextId")) {
                auto next = text(item.find("nextId"));
                node.outputs.push_back({{next.empty() ? "End" : "Continue", {}},
                                        next,
                                        {},
                                        {},
                                        span.field("nextId").range,
                                        true});
            }
        }
        std::vector<unsigned> incoming(nodes.size());
        for (auto& node : nodes)
            for (auto& output : node.outputs)
                for (auto& id : {output.target, output.alternate})
                    if (!id.empty()) {
                        if (ids.contains(id))
                            ++incoming[ids.at(id)];
                        else
                            ++broken;
                    }
        std::vector<bool> reached(nodes.size());
        auto root = [&](int start) {
            roots.push_back(start);
            std::vector<int> pending{start};
            while (!pending.empty()) {
                int i = pending.back();
                pending.pop_back();
                if (reached[i]) continue;
                reached[i] = true;
                for (auto& output : nodes[i].outputs)
                    for (auto& id : {output.target, output.alternate})
                        if (ids.contains(id)) pending.push_back(ids.at(id));
            }
        };
        for (int i = 0; i < int(nodes.size()); ++i)
            if (nodes[i].entry) root(i);
        for (int i = 0; i < int(nodes.size()); ++i)
            if (!reached[i] && !incoming[i]) root(i);
        for (int i = 0; i < int(nodes.size()); ++i)
            if (!reached[i]) root(i);
        return true;
    }
    static std::string quote(std::string_view s) { return Json{}.serialize(Value(s)).value(); }
    template<class Replace>
    void connect(TextEdit<Replace> edit, const Output& output, std::string_view target, bool alternate,
                 bool terminal = false) const {
        auto range = output.range;
        if (output.automatic) {
            edit.splice(range.begin, range.end, target.empty() ? "null" : quote(target));
            return;
        }
        auto json = Json{}.parse(
            std::string_view(edit.text).substr(range.begin, range.end - range.begin));
        if (!json || !json->getIf<Object>()) return;
        auto& obj = *json->getIf<Object>();
        if (terminal) {
            obj.erase("id");
            obj.erase("alternate");
            obj["action"] = target;
        } else if (alternate) {
            if (target.empty())
                obj.erase("alternate");
            else
                obj["alternate"] = target;
        } else {
            obj.erase("action");
            obj["id"] = target;
        }
        edit.splice(range.begin, range.end, Json{}.serialize(*json).value());
    }
    struct NodeDraft {
        std::string name, item;
    };
    // A continuation goes on nextId for automatic lines or the first reply
    // when the profile requires choices. Terminal actions require a reply.
    std::optional<NodeDraft> newNode(int source, std::string_view target = {}, std::string_view action = {}) const {
        if (unsigned(source) >= nodes.size() || (!target.empty() && !action.empty())) return {};
        const auto& from = nodes[source];
        const auto replies = std::max(profile.minReplies, action.empty() ? 0u : 1u);
        if (replies > profile.maxReplies) return {};
        unsigned i = unsigned(nodes.size());
        std::string name;
        do
            name = "node_" + std::to_string(++i);
        while (ids.contains(name));
        const auto next = target.empty() ? std::string("null") : quote(target);
        std::string item = ",\n    {\n      \"id\": " + quote(name) +
                           ",\n      \"characterId\": " + quote(from.speaker) +
                           (profile.requireEntry ? ",\n      \"entry\": false" : "") +
                           (replies ? "" : ",\n      \"nextId\": " + next) +
                           ",\n      \"sentences\": [\"New line\"";
        for (unsigned line = 1; line < profile.sentences; ++line) {
            item += ", \"New line\"";
            if (item.size() > DialogueProfile::limit) return {};
        }
        item += "],\n      \"options\": [";
        for (unsigned i = 0; i < replies; ++i) {
            if (i) item += ", ";
            std::string route;
            if (!i && !target.empty()) route = "\"id\": " + next;
            else if (!i && !action.empty()) route = "\"action\": " + quote(action);
            else if (actions.empty()) route = "\"id\": " + quote(from.name.text);
            else route = "\"action\": " + quote(actions[i % actions.size()]);
            item += "{\"text\": \"New answer\", " + route + "}";
            if (item.size() > DialogueProfile::limit) return {};
        }
        item += "]\n    }";
        if (item.size() > DialogueProfile::limit) return {};
        return NodeDraft{std::move(name), std::move(item)};
    }
    template<class Replace>
    bool addNode(TextEdit<Replace> edit, int source, bool linked) const {
        if (unsigned(source) >= nodes.size()) return false;
        const auto& from = nodes[source];
        if (linked && !canReply(from)) return false;
        const bool automatic = !from.outputs.empty() && from.outputs.front().automatic;
        auto draft = newNode(source, linked && automatic ? std::string_view(from.outputs.front().target)
                                                        : std::string_view{});
        if (!draft) return false;
        const auto& [name, item] = *draft;
        auto end = nodes.back().range.end;
        if (!linked) {
            if (item.size() + edit.text.size() > DialogueProfile::limit) return false;
            edit.splice(end, end, item);
            return true;
        }
        auto begin = from.choices.end - 1;
        auto change = std::string(automatic || from.outputs.empty() ? "" : ", ") +
                      "{\"text\": \"New answer\", \"id\": " + quote(name) + "}";
        std::string patch = edit.text.substr(from.range.begin, end - from.range.begin);
        patch.insert(begin - from.range.begin, change);
        if (automatic) {
            auto at = from.outputs.front().range;
            auto offset = at.begin - from.range.begin + (at.begin > begin ? change.size() : 0);
            patch.replace(offset, at.end - at.begin, "null");
        }
        if (edit.text.size() - (end - from.range.begin) + patch.size() + item.size() > DialogueProfile::limit)
            return false;
        edit.splice(from.range.begin, end, patch + item);
        return true;
    }
    bool canReply(const Node& node) const {
        return (node.outputs.empty() || !node.outputs.front().automatic ? node.outputs.size() : 0) < profile.maxReplies;
    }
    bool canRemoveChoice(const Node& node) const {
        return node.outputs.size() > profile.minReplies && !node.outputs.back().automatic;
    }
    std::string_view removalBlock(int index) const {
        if (index < 0 || index >= int(nodes.size())) return "Invalid node";
        if (nodes.size() < 2) return "Cannot delete the last node";
        const auto& node = nodes[index];
        if (profile.entry == node.name.text) return "Cannot delete the dialogue entry node";
        if (profile.requireEntry && node.entry && std::ranges::count(nodes, true, &Node::entry) == 1)
            return "Select another entry point first";
        if (profile.minReplies)
            for (const auto& other : nodes)
                if (&other != &node && std::ranges::count_if(other.outputs, [&](const Output& out) {
                        return !out.automatic && out.target != node.name.text;
                    }) < profile.minReplies)
                    return "Add another reply to the source node first";
        return {};
    }
    template<class Replace>
    bool removeNode(TextEdit<Replace> edit, int index) const {
        if (!removalBlock(index).empty()) return false;
        const auto& target = nodes[index].name.text;
        std::string_view source = edit.text;
        std::string patch;
        Range span{};
        auto replace = [&](Range range, std::string_view value) {
            if (!span.end)
                span.begin = range.begin;
            else
                patch += source.substr(span.end, range.begin - span.end);
            patch += value;
            span.end = range.end;
        };
        for (int i = 0; i < int(nodes.size()); ++i) {
            const auto& node = nodes[i];
            if (i == index) {
                if (i)
                    replace({nodes[i - 1].range.end, node.range.end}, {});
                else
                    replace({node.range.begin, nodes[1].range.begin}, {});
                continue;
            }
            const auto& outputs = node.outputs;
            if (outputs.empty()) continue;
            if (outputs.front().automatic) {
                if (outputs.front().target == target) replace(outputs.front().range, "null");
                continue;
            }
            for (std::size_t j = 0; j < outputs.size();) {
                const auto& out = outputs[j];
                if (out.target == target) {
                    const auto first = j;
                    while (j < outputs.size() && outputs[j].target == target)
                        ++j;
                    auto begin = first ? outputs[first - 1].range.end : out.range.begin;
                    auto end =
                        !first && j < outputs.size() ? outputs[j].range.begin : outputs[j - 1].range.end;
                    replace({begin, end}, {});
                    continue;
                }
                if (out.alternate == target) {
                    auto value =
                        Json{}.parse(source.substr(out.range.begin, out.range.end - out.range.begin));
                    if (!value || !value->getIf<Object>()) return false;
                    value->getIf<Object>()->erase("alternate");
                    auto encoded = Json{}.serialize(*value);
                    if (!encoded) return false;
                    replace(out.range, *encoded);
                }
                ++j;
            }
        }
        edit.splice(span.begin, span.end, std::move(patch));
        return true;
    }
    template<class Replace>
    void removeChoice(TextEdit<Replace> edit, const Node& node) const {
        const auto& outputs = node.outputs;
        if (!canRemoveChoice(node)) return;
        auto begin = outputs.size() > 1 ? outputs[outputs.size() - 2].range.end : node.choices.begin + 1;
        edit.splice(begin, outputs.back().range.end, "");
    }
};
}
