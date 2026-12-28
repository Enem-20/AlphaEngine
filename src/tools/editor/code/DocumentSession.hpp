#pragma once
#include "CodeDocument.hpp"
#include "ProjectChanges.hpp"
#include <Alpha/Engine/Authoring/DialogueGraphLocales.hpp>
#include <cstdint>
#include <memory>

namespace Editor {
using Alpha::Engine::Authoring::DialogueGraphLocales;
using Alpha::Engine::Authoring::DialogueProfile;

struct OpenFile {
    struct Identity {};
    CodeDocument doc;
    DialogueGraphLocales locales;
    std::shared_ptr<Identity> identity;
    auto pin() {
        if (!identity) identity = std::make_shared<Identity>();
        return identity;
    }
    Status load(const std::filesystem::path& file, bool discard = false) {
        auto revision = doc.history().head();
        auto result = doc.open(file, discard);
        if (result && revision != doc.history().head()) locales = {};
        return result;
    }
};

struct DocumentWriter {
    using Path = std::filesystem::path;
    static Status save(OpenFile& file, std::span<OpenFile*> opened) {
        auto& doc = file.doc;
        if (!DialogueProfile::accepts(doc.path)) return doc.write();
        auto profile = DialogueProfile::load(doc.path);
        if (!profile) return fail(profile.error());
        if (profile->locales.empty()) return doc.write();
        std::map<Path, OpenFile*> docs{{doc.path, &file}};
        for (auto* other : opened)
            if (other->doc.dirty() && std::ranges::contains(profile->locales, other->doc.path))
                docs[other->doc.path] = other;
        std::map<Path, DialogueGraphLocales::Translation> translations;
        for (auto [path, entry] : docs) {
            auto& text = entry->doc;
            translations.try_emplace(path, text.original(), text.text, entry->locales, text.history().head(),
                                     text.history().saved());
        }
        return DialogueGraphLocales::save(
            *profile, translations,
            [&](const Path& path, const auto& source) { return docs.at(path)->doc.encode(source); },
            [&](const Path& path, auto bytes) {
                auto& entry = *docs.at(path);
                auto revision = entry.doc.history().head();
                entry.doc.acceptSaved(std::move(bytes));
                if (revision != entry.doc.history().head()) entry.locales = {};
            });
    }
};

class DocumentSession {
    using Path = std::filesystem::path;
    OpenFile current_;
    std::vector<OpenFile> recent_;
    std::uint64_t draftsRevision_{1};
    static bool changed(const OpenFile& file) {
        auto& doc = file.doc;
        return doc.history().head() != doc.history().saved() && doc.dirty();
    }
    std::vector<OpenFile*> documents() {
        std::vector<OpenFile*> result{&current_};
        for (auto& entry : recent_) result.push_back(&entry);
        return result;
    }
    static bool contains(const Path& parent, const Path& path) {
        auto relative = path.lexically_relative(parent);
        return !relative.empty() && *relative.begin() != "..";
    }

  public:
    auto& current(this auto& self) { return self.current_.doc; }
    auto draftsRevision() const { return draftsRevision_; }
    void draftsChanged() { ++draftsRevision_; }
    void eachDraft(auto&& visit) const {
        for (const auto& file : recent_)
            if (changed(file)) visit(file.doc);
    }
    void eachOpen(auto&& visit) {
        if (!current_.doc.path.empty()) visit(current_);
        for (auto& file : recent_) visit(file);
    }
    void keep(OpenFile file) {
        if (current_.doc.path.empty()) current_ = std::move(file);
        else recent_.push_back(std::move(file));
        draftsChanged();
    }
    const CodeDocument* draft(const Path& path) const {
        if (auto* doc = current_.doc.draft(path)) return doc;
        for (const auto& entry : recent_)
            if (auto* doc = entry.doc.draft(path)) return doc;
        return nullptr;
    }
    bool modified(const Path& path) const {
        return std::ranges::any_of(
            recent_, [&](const auto& entry) { return entry.doc.path == path && changed(entry); });
    }
    bool pending() const { return std::ranges::any_of(recent_, changed); }
    bool modifiedUnder(const Path& path) const {
        if (path.empty())
            return false;
        auto modified = [&](const auto& file) { return contains(path, file.doc.path) && changed(file); };
        return modified(current_) || std::ranges::any_of(recent_, modified);
    }
    Status relocate(const Path& source, const Path& target) {
        draftsChanged();
        auto opened = documents();
        for (auto* file : opened)
            if (contains(source, file->doc.path) && changed(*file))
                return fail("Save or close modified files before moving this entry");
        for (auto* file : opened)
            if (contains(source, file->doc.path)) {
                auto relative = file->doc.path.lexically_relative(source);
                auto destination = relative == Path(".") ? target : target / relative;
                if (auto status = file->load(destination, true); !status)
                    return status;
            }
        return {};
    }
    Status forget(const Path& path) {
        draftsChanged();
        auto opened = documents();
        for (auto* file : opened)
            if (contains(path, file->doc.path) && changed(*file))
                return fail("Save or close modified files before deleting this entry");
        if (contains(path, current_.doc.path))
            current_ = {};
        std::erase_if(recent_, [&](const auto& file) { return contains(path, file.doc.path); });
        return {};
    }
    auto drafts() const {
        std::map<Path, std::string> result;
        auto add = [&](const OpenFile& entry) {
            if (changed(entry)) result.emplace(entry.doc.path, entry.doc.text);
        };
        add(current_);
        for (auto& entry : recent_) add(entry);
        return result;
    }
    Status validateProjectChanges(std::span<const ProjectChange> changes, ProjectChangeDirection direction) {
        auto opened = documents();
        for (const auto& change : changes) {
            auto it = std::ranges::find_if(opened, [&](const auto* file) { return file->doc.path == change.path; });
            auto* file = it == opened.end() ? nullptr : *it;
            const auto& source = change.source(direction);
            if (change.draft) {
                if (!file || file->doc.text != source)
                    return fail("Unsaved editor text changed since preview: " + change.path.filename().string());
            } else if (file && (file->doc.dirty() || file->doc.text != ProjectChanges::normalized(source))) {
                return fail("Open file changed since preview: " + change.path.filename().string());
            }
        }
        return {};
    }
    void acceptProjectChanges(std::span<const ProjectChange> changes, ProjectChangeDirection direction) {
        draftsChanged();
        for (auto* file : documents()) {
            auto it = std::ranges::find(changes, file->doc.path, &ProjectChange::path);
            if (it == changes.end()) continue;
            const auto& target = it->target(direction);
            auto& doc = file->doc;
            if (it->draft) {
                doc.move(0);
                doc.move(doc.text.size(), true);
                doc.replace(target);
            } else {
                doc.acceptSaved(target);
            }
            file->locales = {};
        }
    }
    void acceptRelocation(auto&& destination, std::span<const ProjectChange> changes) {
        draftsChanged();
        for (auto* file : documents()) {
            auto& doc = file->doc;
            if (doc.path.empty()) continue;
            auto target = destination(doc.path);
            auto changed = std::ranges::find(changes, target, &ProjectChange::path);
            if (changed == changes.end() && target == doc.path) continue;
            if (changed == changes.end() && target.extension() == doc.path.extension()) {
                doc.path = std::move(target);
            } else {
                const auto cursor = doc.cursor;
                doc.install(target, changed == changes.end() ? std::move(doc.text) :
                            ProjectChanges::normalized(changed->after));
                doc.move(std::min(cursor, doc.text.size()));
            }
            file->locales = {};
        }
    }
    Path next(bool reverse) const {
        if (recent_.empty()) return {};
        return (reverse ? recent_.front() : recent_.back()).doc.path;
    }
    Status reload() {
        auto status = current_.load(current_.doc.path, true);
        if (status) draftsChanged();
        return status;
    }
    Status open(const Path& file, bool cycle) {
        if (current_.doc.path == file) {
            auto status = current_.load(file);
            if (status) draftsChanged();
            return status;
        }
        auto it = std::ranges::find_if(recent_, [&](const auto& entry) { return entry.doc.path == file; });
        if (current_.doc.path.empty() && it == recent_.end()) return current_.load(file);
        OpenFile fresh;
        auto& next = it == recent_.end() ? fresh : *it;
        if (!changed(next)) {
            if (auto result = next.load(file); !result) return result;
        }
        std::swap(current_, next);
        draftsChanged();
        if (next.doc.path.empty()) recent_.erase(it);
        else if (it == recent_.end()) {
            recent_.push_back(std::move(fresh));
            if (recent_.size() > 8) {
                auto oldest = std::ranges::find_if(recent_, [](const auto& file) {
                    return !changed(file) && file.identity.use_count() <= 1;
                });
                if (oldest != recent_.end()) recent_.erase(oldest);
            }
        } else if (cycle) std::rotate(recent_.begin(), it, it + 1);
        else std::rotate(it, it + 1, recent_.end());
        return {};
    }
    Status save() {
        draftsChanged();
        auto docs = documents();
        return DocumentWriter::save(current_, docs);
    }
    Status saveAll(Path& failed) {
        draftsChanged();
        auto docs = documents();
        for (auto* entry : docs) {
            if (!changed(*entry)) continue;
            if (auto status = DocumentWriter::save(*entry, docs); !status) {
                failed = entry->doc.path;
                return status;
            }
        }
        return {};
    }
};
}
