#pragma once

#include "DialogueGraphData.hpp"
#include <Alpha/Engine/SaveFile.hpp>
#include <filesystem>
#include <span>
#include <set>

namespace Alpha::Engine::Authoring {
class DialogueGraphLocales {
    using Path = std::filesystem::path;
    using Status = Alpha::Engine::Status;
    using Json = Alpha::Json::Codec;
    using Value = Alpha::Json::Value;
    using Object = Alpha::Json::Object;
    using Array = Alpha::Json::Array;
    using Text = std::string_view;
    template <class T> using Result = Alpha::Engine::Result<T>;
    static constexpr std::size_t limit = DialogueProfile::limit;
    static constexpr Text bom = "\xef\xbb\xbf";

    struct Route {
        Text target, alternate, action;
        bool operator==(const Route&) const = default;
    };
    struct Node {
        Text id, speaker, next;
        bool entry{}, flagged{};
        std::size_t lines{};
        std::vector<Route> options;
        bool operator==(const Node&) const = default;
    };
    struct Graph {
        std::vector<Node> nodes;
        std::map<Text, std::size_t> index;
    };
    struct Change {
        Path path;
        std::string before, after;
    };
    unsigned restoreAt_{};
    std::vector<Change> removed_;

    template <class T> static const T* field(const Value& value, Text key) {
        auto* item = value.find(key);
        return item ? item->getIf<T>() : nullptr;
    }
    static Text text(const Value& value, Text key) {
        auto* s = field<std::string>(value, key);
        return s && !s->contains('\0') ? Text(*s) : Text{};
    }
    static Text content(Text source) { return source.starts_with(bom) ? source.substr(bom.size()) : source; }
    static Result<std::string> read(const Path& path, DialogueProfile::Reader reader = readDocumentFile) {
        std::error_code ec;
        if (std::filesystem::is_symlink(path, ec) || ec || !std::filesystem::is_regular_file(path, ec) ||
            std::filesystem::file_size(path, ec) > limit || ec)
            return Alpha::Engine::fail("Missing, linked or oversized dialogue file " +
                                       path.filename().string());
        auto bytes = reader(path);
        if (bytes && bytes->size() > limit) return Alpha::Engine::fail("Dialogue exceeds 2 MiB");
        return bytes;
    }

    static Result<Graph> graph(const Value& root) {
        using Alpha::Engine::fail;
        auto* speakers = field<Array>(root, "characters");
        auto* nodes = field<Array>(root, "nodes");
        if (!speakers || !nodes || nodes->empty()) return fail("Expected dialogue characters and nodes");
        std::set<Text> characters;
        for (const auto& speaker : *speakers) {
            auto id = text(speaker, "id");
            if (id.empty() || !characters.insert(id).second || !field<std::string>(speaker, "name"))
                return fail("Invalid dialogue character");
        }
        Graph result;
        for (const auto& item : *nodes) {
            auto id = text(item, "id");
            if (id.empty() || !result.index.emplace(id, result.index.size()).second)
                return fail("Missing or duplicate dialogue node id");
        }
        for (const auto& item : *nodes) {
            Node node{
                .id = text(item, "id"), .speaker = text(item, "characterId"), .next = text(item, "nextId")};
            auto* sentences = field<Array>(item, "sentences");
            auto* choices = field<Array>(item, "options");
            if (!characters.contains(node.speaker) || !sentences || sentences->empty() || !choices)
                return fail("Invalid dialogue node " + std::string(node.id));
            if (auto* next = item.find("nextId"); next && !next->getIf<std::nullptr_t>() &&
                                                  (!result.index.contains(node.next) || !choices->empty()))
                return fail("Invalid nextId in " + std::string(node.id));
            if (auto* entry = item.find("entry")) {
                if (!entry->getIf<bool>()) return fail("Expected a boolean entry flag");
                node.entry = *entry->getIf<bool>();
                node.flagged = true;
            }
            node.lines = sentences->size();
            for (const auto& line : *sentences)
                if (!line.getIf<std::string>() || line.getIf<std::string>()->empty())
                    return fail("Expected a nonempty dialogue sentence");
            for (const auto& choice : *choices) {
                Route route{text(choice, "id"), text(choice, "alternate"), text(choice, "action")};
                if (text(choice, "text").empty() || bool(choice.find("id")) == bool(choice.find("action")) ||
                    (choice.find("id") && !result.index.contains(route.target)) ||
                    (choice.find("action") && route.action.empty()) ||
                    (choice.find("alternate") &&
                     (route.target.empty() || !result.index.contains(route.alternate))))
                    return fail("Invalid dialogue choice in " + std::string(node.id));
                node.options.push_back(route);
            }
            result.nodes.push_back(std::move(node));
        }
        return result;
    }

    static void copyKeys(Value& to, const Value& from, std::initializer_list<const char*> keys) {
        auto& object = *to.getIf<Object>();
        for (auto key : keys) {
            if (auto* value = from.find(key))
                object[key] = *value;
            else
                object.erase(key);
        }
    }
    using ReplyMap = std::vector<std::vector<std::size_t>>;
    static Result<ReplyMap> matchReplies(const Graph& old, const Graph& next, const Array& previous,
                                         const Array& source) {
        ReplyMap matches(next.nodes.size());
        for (std::size_t i = 0; i < next.nodes.size(); ++i) {
            const auto& node = next.nodes[i];
            auto found = old.index.find(node.id);
            if (found == old.index.end()) continue;
            const auto& prior = old.nodes[found->second].options;
            const auto& a = *field<Array>(previous[found->second], "options");
            const auto& b = *field<Array>(source[i], "options");
            std::size_t j = 0;
            for (std::size_t k = 0; k < b.size(); ++k) {
                const auto& route = node.options[k];
                while (j < a.size() && !prior[j].target.empty() && !next.index.contains(prior[j].target) &&
                       (a.size() - j > b.size() - k || text(a[j], "text") != text(b[k], "text")))
                    ++j;
                if (j == a.size()) break;
                if (b.size() - k > a.size() - j && !route.target.empty() &&
                    !old.index.contains(route.target)) {
                    matches[i].push_back(a.size());
                    continue;
                }
                if (b.size() < a.size() && text(a[j], "text") != text(b[k], "text") &&
                    (prior[j].target != route.target || prior[j].action != route.action))
                    return Alpha::Engine::fail("Cannot match translated reply in " + std::string(node.id));
                matches[i].push_back(j++);
            }
        }
        return matches;
    }
    static Value localize(Value node, const Value& source, const std::vector<std::size_t>& replies) {
        copyKeys(node, source, {"entry", "characterId", "nextId"});
        auto& fields = *node.getIf<Object>();
        auto& lines = *fields.at("sentences").getIf<Array>();
        const auto& incoming = *field<Array>(source, "sentences");
        if (lines.size() > incoming.size()) lines.resize(incoming.size());
        lines.insert(lines.end(), incoming.begin() + lines.size(), incoming.end());
        auto& items = *fields.at("options").getIf<Array>();
        const auto& choices = *field<Array>(source, "options");
        Array translated;
        translated.reserve(choices.size());
        for (std::size_t i = 0; i < choices.size(); ++i) {
            if (i >= replies.size() || replies[i] >= items.size())
                translated.push_back(choices[i]);
            else {
                translated.push_back(std::move(items[replies[i]]));
                copyKeys(translated.back(), choices[i], {"id", "alternate", "action"});
            }
        }
        items = std::move(translated);
        return node;
    }
    static Result<std::string> merge(Text bytes, const Graph& old, const Graph& next, const Array& source,
                                     const ReplyMap& matches) {
        using Alpha::Engine::fail;
        const auto body = content(bytes);
        auto doc = Json{}.parse(body);
        if (!doc) return fail(doc.error());
        auto existing = graph(*doc);
        if (!existing) return fail(existing.error());
        if (existing->nodes != old.nodes) return fail("Dialogue locale topology conflict");
        DialogueGraphData layout;
        if (!layout.load(body)) return fail(layout.error);
        const auto& translations = *field<Array>(*doc, "nodes");
        const auto separator = body.contains("\r\n") ? ",\r\n    " : ",\n    ";
        auto first = layout.nodes.front().range.begin;
        auto last = layout.nodes.back().range.end;
        std::string out(bytes.substr(0, bytes.size() - body.size() + first));
        for (std::size_t i = 0; i < next.nodes.size(); ++i) {
            if (i && i < layout.nodes.size()) {
                auto from = layout.nodes[i - 1].range.end;
                out += body.substr(from, layout.nodes[i].range.begin - from);
            } else if (i)
                out += separator;
            auto it = old.index.find(next.nodes[i].id);
            if (it != old.index.end() && old.nodes[it->second] == next.nodes[i]) {
                auto range = layout.nodes[it->second].range;
                out += body.substr(range.begin, range.end - range.begin);
            } else {
                auto encoded = Json{}.serialize(
                    it == old.index.end() ? source[i]
                                          : localize(translations[it->second], source[i], matches[i]));
                if (!encoded) return fail(encoded.error());
                out += *encoded;
            }
        }
        out += body.substr(last);
        if (out.size() > limit) return fail("Translated dialogue exceeds 2 MiB");
        auto updated = Json{}.parse(content(out));
        if (!updated) return fail(updated.error());
        auto check = graph(*updated);
        if (!check || check->nodes != next.nodes) return fail("Incompatible dialogue translation");
        return out;
    }

    static Status validate(const Graph& graph, const DialogueProfile& profile) {
        using Alpha::Engine::fail;
        if (!profile.entry.empty() && !graph.index.contains(profile.entry))
            return fail("Missing dialogue manifest entry node");
        if (profile.requireEntry && !std::ranges::any_of(graph.nodes, &Node::entry))
            return fail("Missing dialogue entry point");
        for (const auto& node : graph.nodes) {
            if ((profile.requireEntry && !node.flagged) ||
                (profile.sentences && node.lines != profile.sentences) ||
                node.options.size() < profile.minReplies || node.options.size() > profile.maxReplies)
                return fail("Dialogue profile mismatch in " + std::string(node.id));
            if (!profile.actions.empty())
                for (const auto& route : node.options)
                    if (!route.action.empty() && std::ranges::find(profile.actions, route.action) == profile.actions.end())
                        return fail("Unsupported dialogue action " + std::string(route.action));
        }
        return {};
    }

    struct Draft {
        Value original, edited;
        Graph old, next;

        Status prepare(const std::string& before, const std::string& after, const DialogueProfile& profile) {
            using Alpha::Engine::fail;
            auto parse = [&](const auto& source, Value& document, Graph& structure) -> Status {
                auto parsed = Json{}.parse(source);
                if (!parsed) return fail(parsed.error());
                document = std::move(*parsed);
                auto shape = graph(document);
                if (!shape) return fail(shape.error());
                structure = std::move(*shape);
                return {};
            };
            if (auto result = parse(before, original, old); !result) return result;
            if (auto result = parse(after, edited, next); !result) return result;
            return validate(next, profile);
        }

        bool losesEdits(const Graph& target, const ReplyMap& matches) const {
            const auto& a = *field<Array>(original, "nodes");
            const auto& b = *field<Array>(edited, "nodes");
            for (std::size_t i = 0; i < a.size(); ++i) {
                if (a[i] == b[i]) continue;
                auto found = target.index.find(old.nodes[i].id);
                if (found == target.index.end()) return true;
                const auto j = found->second;
                const auto& x = *field<Array>(a[i], "sentences");
                const auto& y = *field<Array>(b[i], "sentences");
                for (std::size_t k = target.nodes[j].lines; k < x.size(); ++k)
                    if (x[k] != y[k]) return true;
                const auto& u = *field<Array>(a[i], "options");
                const auto& v = *field<Array>(b[i], "options");
                for (std::size_t k = 0; k < u.size(); ++k)
                    if (u[k] != v[k] && !std::ranges::contains(matches[j], k)) return true;
            }
            return false;
        }
    };

    static Status commit(const std::map<Path, Change>& changes) {
        using namespace Alpha::Engine;
        auto it = changes.begin();
        Status status{};
        for (; it != changes.end(); ++it) {
            const auto& change = it->second;
            auto current = read(change.path);
            if (!current || *current != change.before) {
                status = fail("Dialogue changed on disk / " + change.path.filename().string());
                break;
            }
            status = writeDocumentFile(change.path, change.after);
            if (!status) break;
        }
        if (!status)
            while (it != changes.begin()) {
                const auto& change = (--it)->second;
                auto current = read(change.path);
                if (!current || *current != change.after || !writeDocumentFile(change.path, change.before))
                    status.error() += " / Cannot restore " + change.path.filename().string();
            }
        return status;
    }

  public:
    struct Translation {
        const std::string& original;
        const std::string& text;
        DialogueGraphLocales& history;
        unsigned currentRevision, savedRevision;
    };
    struct Plan {
        std::map<Path, Change> changes;
        Path driver;
        unsigned restoreAt{};
        std::vector<Change> removed;
        void remember(DialogueGraphLocales& history) {
            history.restoreAt_ = restoreAt;
            history.removed_ = std::move(removed);
        }
    };
    static Result<Plan> prepare(const DialogueProfile& profile, const std::map<Path, Translation>& docs,
                                auto encode, DialogueProfile::Reader reader = readDocumentFile) {
        Plan plan;
        std::map<Path, Draft> drafts;
        auto& changes = plan.changes;
        const Path* driver{};
        for (const auto& [path, doc] : docs) {
            auto bytes = read(path, reader);
            if (!bytes || *bytes != encode(path, doc.original))
                return fail("Dialogue changed on disk / " + path.filename().string());
            auto encoded = encode(path, doc.text);
            if (encoded.size() > limit) return fail("Dialogue exceeds 2 MiB");
            auto& draft = drafts[path];
            if (auto status = draft.prepare(doc.original, doc.text, profile); !status)
                return fail(path.filename().string() + " / " + status.error());
            if (draft.old.nodes != draft.next.nodes) {
                if (driver && drafts.at(*driver).next.nodes != draft.next.nodes)
                    return fail("Conflicting dialogue structure changes");
                driver = &path;
            }
            changes.emplace(path, Change{path, std::move(*bytes), std::move(encoded)});
        }
        std::vector<Change> removed;
        if (driver) {
            const auto& draft = drafts.at(*driver);
            const auto& source = *field<Array>(draft.edited, "nodes");
            auto matches = matchReplies(draft.old, draft.next, *field<Array>(draft.original, "nodes"), source);
            if (!matches) return fail(matches.error());
            const auto& history = docs.at(*driver).history;
            for (const auto& path : profile.locales) {
                if (path == *driver) continue;
                auto& change = changes[path];
                if (auto it = drafts.find(path); it != drafts.end()) {
                    const auto& other = it->second;
                    if (other.old.nodes != draft.old.nodes) return fail("Dialogue locale topology conflict");
                    if (other.next.nodes == draft.next.nodes) continue;
                    if (other.losesEdits(draft.next, *matches))
                        return fail("Unsaved translation would be deleted / " + path.filename().string());
                } else {
                    auto bytes = read(path, reader);
                    if (!bytes) return fail(bytes.error());
                    change = {path, *bytes, std::move(*bytes)};
                }
                if (history.restoreAt_ && docs.at(*driver).currentRevision == history.restoreAt_) {
                    auto saved = std::ranges::find(history.removed_, path, &Change::path);
                    if (saved == history.removed_.end() || saved->after != change.after)
                        return fail("Translation changed since node deletion");
                    change.after = saved->before;
                } else {
                    auto out = merge(change.after, draft.old, draft.next, source, *matches);
                    if (!out) return fail(path.filename().string() + " / " + out.error());
                    if (draft.old.nodes.size() > draft.next.nodes.size())
                        removed.push_back({path, std::move(change.after), *out});
                    change.after = std::move(*out);
                }
            }
        }
        if (driver) {
            plan.driver = *driver;
            plan.restoreAt = removed.empty() ? 0 : docs.at(*driver).savedRevision;
            plan.removed = std::move(removed);
        }
        return plan;
    }
    static Status save(const DialogueProfile& profile, const std::map<Path, Translation>& docs,
                       auto encode, auto accept) {
        auto plan = prepare(profile, docs, encode);
        if (!plan) return fail(plan.error());
        if (auto status = commit(plan->changes); !status) return status;
        if (!plan->driver.empty()) plan->remember(docs.at(plan->driver).history);
        for (const auto& [path, doc] : docs)
            accept(path, std::move(plan->changes.at(path).after));
        return {};
    }
};
}
