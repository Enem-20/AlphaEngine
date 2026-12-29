#pragma once

#include "OpenFile.hpp"
#include <map>
#include <set>
#include <span>

namespace Editor {
class LinkedHistory {
    using Identity = OpenFile::Identity;
    using Documents = std::map<const Identity*, CodeDocument*>;

  public:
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

    using Steps = std::vector<Step>;

  private:
    struct Group {
        Steps steps;
        bool pending{true};
        bool contains(const OpenFile& file) const {
            return std::ranges::any_of(steps, [&](const Step& step) { return step.file == file.identity; });
        }
    };
    std::vector<Group> groups_;
    Documents linked(std::span<OpenFile* const> opened) {
        Documents docs;
        for (auto* file : opened)
            if (file->identity) docs.emplace(file->identity.get(), &file->doc);
        std::erase_if(groups_, [&](const Group& group) {
            return !group.pending && std::ranges::none_of(group.steps, [&](const Step& step) {
                return step.resolve(docs);
            });
        });
        return docs;
    }

  public:
    struct Batch {
        std::set<OpenFile*> files;
        std::vector<Group*> groups;
        void saved() const {
            for (auto* group : groups) group->pending = false;
        }
    };
    bool empty() const { return groups_.empty(); }
    bool pending(const OpenFile& file) const {
        return file.identity && std::ranges::any_of(groups_, [&](const Group& group) {
            return group.pending && group.contains(file);
        });
    }
    void record(std::span<OpenFile* const> opened, Steps steps) {
        if (!groups_.empty()) linked(opened);
        if (steps.size() > 1) groups_.push_back({std::move(steps)});
    }
    Status expand(Batch& batch, std::span<OpenFile* const> opened) {
        if (groups_.empty()) return {};
        std::map<const Identity*, OpenFile*> files;
        for (auto* file : opened)
            if (file->identity) files.emplace(file->identity.get(), file);
        std::map<const Identity*, std::vector<Group*>> links;
        for (auto& group : groups_)
            if (group.pending)
                for (const auto& step : group.steps) links[step.file.get()].push_back(&group);
        std::vector<OpenFile*> queue(batch.files.begin(), batch.files.end());
        std::set<Group*> visited;
        while (!queue.empty()) {
            auto* current = queue.back();
            queue.pop_back();
            if (!current->identity) continue;
            for (auto* group : links[current->identity.get()]) {
                if (!visited.insert(group).second) continue;
                batch.groups.push_back(group);
                for (const auto& step : group->steps) {
                    auto it = files.find(step.file.get());
                    if (it == files.end()) return fail("Cannot save an incomplete rename");
                    if (batch.files.insert(it->second).second) queue.push_back(it->second);
                }
            }
        }
        return {};
    }
    Result<bool> checkout(std::span<OpenFile* const> opened, unsigned id) {
        auto& doc = opened.front()->doc;
        if (!doc.editable()) return fail(doc.readOnlyReason());
        const auto& history = doc.history();
        if (id == history.head() || !history.contains(id)) return false;
        const auto docs = linked(opened);
        std::map<unsigned, Group*> groups;
        for (auto& group : groups_)
            for (const auto& step : group.steps)
                if (step.resolve(docs) == &doc) groups.emplace(step.after.id, &group);
        if (groups.empty()) {
            doc.checkout(id);
            return false;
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
        std::vector<Group*> crossed;
        auto plan = [&](unsigned revision, bool redo) -> Status {
            const auto group = groups.find(revision);
            if (group == groups.end()) return {};
            crossed.push_back(group->second);
            for (const auto& step : group->second->steps) {
                auto* other = step.resolve(docs);
                if (!other) return fail("Cannot change the whole rename because a linked file lost its history");
                if (!other->editable()) return fail("Cannot change a rename with a read-only file");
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
            if (auto result = plan(child, false); !result) return fail(result.error());
        for (auto it = forward.rbegin(); it != forward.rend(); ++it)
            if (auto result = plan(*it, true); !result) return fail(result.error());
        doc.checkout(id);
        if (cursor) cursor->restore(doc);
        for (auto& [other, revision] : targets) {
            other->checkout(revision.id);
            revision.position.restore(*other);
        }
        for (auto* group : crossed) group->pending = !group->pending;
        return !crossed.empty();
    }
};
}
