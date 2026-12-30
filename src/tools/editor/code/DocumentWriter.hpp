#pragma once
#include "EditorProject.hpp"

#include "OpenFile.hpp"
#include "ProjectChanges.hpp"
#include <functional>
#include <map>
#include <set>

namespace Editor {
class DocumentWriter {
    using Path = std::filesystem::path;
    std::map<Path, OpenFile*> opened_;
    std::vector<ProjectChange> changes_;
    std::vector<DialogueGraphLocales::Plan> locales_;
    std::set<Path> staged_;
    Path& failed_;
    const ProjectFiles* provider_{};
    const ProjectFiles& storage() const { return provider_ ? *provider_ : Editor::project.files(); }

    Status stage(const Path& path, std::string before, std::string after) {
        failed_ = path;
        if (!staged_.insert(path).second) return fail("Duplicate document in save operation");
        if (auto it = opened_.find(path); it != opened_.end()) {
            const auto& doc = it->second->doc;
            if (&doc.storage() != &storage()) return fail("Cannot mix file providers in one save");
            if (!doc.editable()) return fail(doc.readOnlyReason());
            if (!doc.dirty() && doc.encode(doc.original()) != before)
                return fail("Open translation changed on disk");
        }
        changes_.push_back({path, std::move(before), std::move(after)});
        return {};
    }
    Status dialogue(const Path& path, const DialogueProfile& profile) {
        std::map<Path, DialogueGraphLocales::Translation> translations;
        for (const auto& name : profile.locales) {
            const auto found = opened_.find(name);
            if (found == opened_.end()) continue;
            auto& entry = *found->second;
            const auto& doc = entry.doc;
            if (name == path || doc.dirty())
                translations.try_emplace(name, doc.original(), doc.text, entry.locales, doc.history().head(),
                                         doc.history().saved());
        }
        auto plan = DialogueGraphLocales::prepare(profile, translations, [&](const Path& name, const auto& text) {
            return opened_.at(name)->doc.encode(text);
        }, storage().read);
        if (!plan) return fail(plan.error());
        for (auto& [name, entry] : plan->changes)
            if (auto result = stage(name, std::move(entry.before), std::move(entry.after)); !result) return result;
        if (!plan->driver.empty()) {
            plan->changes.clear();
            locales_.push_back(std::move(*plan));
        }
        return {};
    }

  public:
    using Saved = std::function<void(const Path&)>;
    using Validate = std::function<Status(const Path&)>;
    DocumentWriter(std::span<OpenFile* const> opened, Path& failed) : failed_(failed) {
        for (auto* file : opened) opened_.emplace(file->doc.path, file);
    }
    Status prepare(const CodeDocument& doc) {
        if (!provider_) provider_ = &doc.storage();
        if (provider_ != &doc.storage()) return fail("Cannot mix file providers in one save");
        const auto& path = doc.path;
        if (staged_.contains(path)) return {};
        failed_ = path;
        if (path.empty()) return fail("No file selected");
        if (DialogueProfile::accepts(path)) {
            auto profile = DialogueProfile::load(path, storage().read);
            if (!profile) return fail(profile.error());
            if (!profile->locales.empty()) return dialogue(path, *profile);
        }
        return stage(path, doc.encode(doc.original()), doc.encode(doc.text));
    }
    Status commit(const Path& projectRoot, ProjectChanges::Progress progress, void* context, const Saved& saved = {},
                  const Validate& validate = {}) {
        if (changes_.empty()) return {};
        if (validate)
            for (const auto& change : changes_) {
                if (change.before == change.after) continue;
                failed_ = change.path;
                if (auto status = validate(change.path); !status) return status;
            }
        struct Tracker {
            DocumentWriter& plan;
            ProjectChanges::Progress progress;
            void* context;
        } tracker{*this, progress, context};
        const auto track = [](void* data, ProjectChangePhase phase, std::size_t count, std::size_t total) {
            auto& [plan, report, user] = *static_cast<Tracker*>(data);
            if (phase != ProjectChangePhase::Rollback && count < total) plan.failed_ = plan.changes_[count].path;
            if (report) report(user, phase, count, total);
        };
        const auto root = projectRoot.empty() ? changes_.front().path.root_path() : projectRoot;
        if (auto status = storage().commit(root, changes_, ProjectChangeDirection::Replace, {}, track, &tracker);
            !status) return status;
        for (auto& plan : locales_) plan.remember(opened_.at(plan.driver)->locales);
        for (auto& change : changes_) {
            if (saved && change.before != change.after) saved(change.path);
            const auto found = opened_.find(change.path);
            if (found == opened_.end()) continue;
            auto& entry = *found->second;
            const auto revision = entry.doc.history().head();
            entry.doc.acceptSaved(std::move(change.after));
            if (revision != entry.doc.history().head()) entry.locales = {};
        }
        failed_.clear();
        return {};
    }
};
}
