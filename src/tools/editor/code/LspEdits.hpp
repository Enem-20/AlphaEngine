#pragma once

#include "DocumentSession.hpp"
#include "LspServers.hpp"
#include "LspTypes.hpp"
#include <map>
#include <optional>
#include <span>

namespace Editor {
class LspEdits {
    using Path = std::filesystem::path;
    using Edits = std::vector<const LspEdit*>;
    using Identity = OpenFile::Identity;
    using Documents = std::map<const Identity*, CodeDocument*>;

    struct Position {
        std::size_t cursor{}, anchor{};

        void restore(CodeDocument& doc) const {
            doc.move(anchor);
            doc.move(cursor, true);
        }
    };
    struct Revision {
        unsigned id;
        Position position;
    };
    struct Step {
        std::shared_ptr<Identity> file;
        Revision before, after;
        CodeDocument* resolve(const Documents& docs) const {
            const auto it = docs.find(file.get());
            if (it == docs.end()) return nullptr;
            const auto& history = it->second->history();
            return history.contains(before.id) && history.contains(after.id) ? it->second : nullptr;
        }
    };
    using Group = std::vector<Step>;
    std::vector<Group> groups_;

    struct Patch {
        OpenFile* file{};
        std::size_t start{}, end{};
        std::string text;
        Position position;

        Status prepare(OpenFile& target, Edits& edits, std::string_view oldName) {
            file = &target;
            auto& doc = target.doc;
            position = {doc.cursor, doc.anchor};
            const std::string_view source = doc.text;
            std::stable_sort(edits.begin(), edits.end(), [](auto* a, auto* b) {
                if (a->range.start != b->range.start) return a->range.start < b->range.start;
                return a->range.end < b->range.end;
            });
            LspPosition previous{};
            auto advance = [&](LspPosition to) -> std::optional<std::size_t> {
                if (to < previous) return {};
                LspPosition offset{to.line - previous.line, to.character};
                if (to.line == previous.line) offset.character -= previous.character;
                auto bytes = lspOffset(source.substr(end), offset);
                if (!bytes) return {};
                previous = to;
                end += *bytes;
                return end;
            };
            for (const auto* edit : edits) {
                const auto last = end;
                const auto first = advance(edit->range.start);
                if (!first || !advance(edit->range.end)) return fail("Invalid or overlapping rename ranges");
                if (!oldName.empty() && source.substr(*first, end - *first) != oldName)
                    return fail("Rename source changed");
                if (edit->text.contains('\0')) return fail("Invalid replacement text");
                if (edit == edits.front())
                    start = *first;
                else
                    text.append(source.substr(last, *first - last));
                auto value = CodeDocument::normalize(edit->text);
                auto moved = [&](std::size_t at, std::size_t& mapped) {
                    if (at < *first) return;
                    auto prefix = at < end ? std::min(at - *first, value.size()) : value.size();
                    while (prefix && prefix < value.size() && (value[prefix] & 0xc0) == 0x80) --prefix;
                    mapped = start + text.size() + prefix + (at > end ? at - end : 0);
                };
                moved(doc.cursor, position.cursor);
                moved(doc.anchor, position.anchor);
                text += value;
            }
            return {};
        }
        bool changed() const { return std::string_view(file->doc.text).substr(start, end - start) != text; }
        Step commit() {
            auto& doc = file->doc;
            const Revision before{doc.history().head(), {doc.cursor, doc.anchor}};
            doc.move(start);
            doc.move(end, true);
            doc.replace(std::move(text));
            position.restore(doc);
            return {file->pin(), before, {doc.history().head(), position}};
        }
    };

    Documents linked(DocumentSession& session) {
        Documents docs;
        session.eachOpen([&](OpenFile& file) {
            if (file.identity) docs.emplace(file.identity.get(), &file.doc);
        });
        std::erase_if(groups_, [&](const Group& group) {
            return std::ranges::none_of(group, [&](const Step& step) { return step.resolve(docs); });
        });
        return docs;
    }

  public:
    Status apply(DocumentSession& session, const Path& root, std::span<const LspEdit> edits,
                 std::string_view oldName = {}) {
        if (edits.empty()) return fail("No rename edits");
        std::error_code error;
        const auto base = std::filesystem::canonical(root, error);
        if (error) return fail("Cannot locate project directory");
        std::map<Path, Edits> files;
        for (const auto& edit : edits) {
            if (edit.path.empty()) return fail("Missing rename path");
            const auto path = (base / edit.path).lexically_normal();
            files[path].push_back(&edit);
        }
        std::map<Path, OpenFile*> opened;
        session.eachOpen([&](OpenFile& file) { opened.emplace(file.doc.path, &file); });
        std::map<Path, OpenFile> fresh;
        std::vector<Patch> patches;
        for (auto& [path, changes] : files) {
            const auto name = path.filename().string();
            if (lspLanguage(path) == LspLanguage::None || !ProjectChanges::inside(base, path))
                return fail("Rename expects a project source file: " + name);
            auto found = opened.find(path);
            OpenFile* file;
            if (found == opened.end()) {
                file = &fresh[path];
                if (auto result = file->load(path); !result) return fail(name + ": " + result.error());
            } else {
                file = found->second;
                const auto disk = readDocumentFile(path);
                if (!disk || *disk != file->doc.encode(file->doc.original()))
                    return fail("File changed on disk: " + name);
            }
            Patch patch;
            if (auto result = patch.prepare(*file, changes, oldName); !result)
                return fail(name + ": " + result.error());
            if (patch.changed()) patches.push_back(std::move(patch));
        }
        if (patches.empty()) return {};
        Group group;
        for (auto& patch : patches) group.push_back(patch.commit());
        for (auto& [path, file] : fresh)
            if (file.doc.dirty()) session.keep(std::move(file));
        if (!groups_.empty()) linked(session);
        if (group.size() > 1) groups_.push_back(std::move(group));
        session.draftsChanged();
        return {};
    }

    Status checkout(DocumentSession& session, unsigned id) {
        auto& doc = session.current();
        const auto& history = doc.history();
        if (id == history.head() || !history.contains(id)) return {};
        if (groups_.empty()) {
            doc.checkout(id);
            return {};
        }
        const auto docs = linked(session);
        std::map<unsigned, const Group*> groups;
        for (const auto& group : groups_)
            for (const auto& step : group)
                if (step.resolve(docs) == &doc) groups.emplace(step.after.id, &group);
        if (groups.empty()) {
            doc.checkout(id);
            return {};
        }
        std::map<unsigned, unsigned> parents;
        history.each([&](unsigned child, unsigned parent, const auto&...) { parents.emplace(child, parent); });
        std::vector<unsigned> back, forward;
        unsigned up = history.head(), down = id;
        while (up != down) {
            if (up > down) {
                back.push_back(up);
                up = parents.at(up);
            } else {
                forward.push_back(down);
                down = parents.at(down);
            }
        }
        std::map<CodeDocument*, Revision> targets;
        std::optional<Position> cursor;
        auto plan = [&](unsigned revision, bool redo) -> Status {
            const auto group = groups.find(revision);
            if (group == groups.end()) return {};
            for (const auto& step : *group->second) {
                auto* other = step.resolve(docs);
                if (!other) return fail("Cannot change the whole rename because a linked file lost its history");
                const auto& from = redo ? step.before : step.after;
                const auto& to = redo ? step.after : step.before;
                if (other == &doc) {
                    if (to.id == id) cursor = to.position;
                    continue;
                }
                const auto it = targets.find(other);
                const auto head = it == targets.end() ? other->history().head() : it->second.id;
                if (head != from.id)
                    return fail("Resolve later edits in " + other->path.filename().string() +
                                " before changing this rename");
                targets[other] = to;
            }
            return {};
        };
        for (auto child : back)
            if (auto result = plan(child, false); !result) return result;
        for (auto it = forward.rbegin(); it != forward.rend(); ++it)
            if (auto result = plan(*it, true); !result) return result;
        doc.checkout(id);
        if (cursor) cursor->restore(doc);
        for (auto& [other, revision] : targets) {
            other->checkout(revision.id);
            revision.position.restore(*other);
        }
        if (!targets.empty()) session.draftsChanged();
        return {};
    }
    Status undo(DocumentSession& session, bool redo = false) {
        return checkout(session, session.current().history().target(redo));
    }
};
}
