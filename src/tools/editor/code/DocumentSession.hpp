#pragma once

#include "DocumentWriter.hpp"
#include "EditorProject.hpp"
#include "LinkedHistory.hpp"

namespace Editor {
class DocumentSession {
    using Path = std::filesystem::path;
    LinkedHistory linked_;
    OpenFile current_;
    std::vector<OpenFile> recent_;
    bool (*writeFilter_)(const Path&){};
    DocumentWriter::Saved saved_;
    DocumentWriter::Validate validate_;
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
    Status write(bool all, Path& failed, ProjectChanges::Progress progress = nullptr, void* context = nullptr) {
        failed.clear();
        auto docs = documents();
        LinkedHistory::Batch batch;
        for (auto* file : docs)
            if (all ? changed(*file) && permits(file->doc.path) : file == &current_) batch.files.insert(file);
        if (batch.files.empty()) return {};
        failed = current_.doc.path;
        if (auto status = linked_.expand(batch, docs); !status) return status;
        DocumentWriter writer(docs, failed);
        for (auto* file : docs) {
            if (!batch.files.contains(file)) continue;
            // A linked rename is indivisible, including files outside the current write scope.
            if (!permits(file->doc.path)) return fail("Stop Play to save " + file->doc.path.filename().string());
            if (auto status = writer.prepare(file->doc); !status) return status;
        }
        if (auto status = writer.commit(project.root, progress, context, saved_, validate_); !status) return status;
        batch.saved();
        draftsChanged();
        return {};
    }
    static bool contains(const Path& parent, const Path& path) {
        auto relative = path.lexically_relative(parent);
        return !relative.empty() && *relative.begin() != "..";
    }

  public:
    void onSaved(DocumentWriter::Saved saved) { saved_ = std::move(saved); }
    void validateSave(DocumentWriter::Validate validate) { validate_ = std::move(validate); }
    void limitWrites(bool (*filter)(const Path&)) { writeFilter_ = filter; }
    bool permits(const Path& path) const { return !writeFilter_ || writeFilter_(path); }
    auto& current(this auto& self) { return self.current_.doc; }
    auto draftsRevision() const { return draftsRevision_; }
    void draftsChanged() { ++draftsRevision_; }
    void record(LinkedHistory::Steps steps) {
        if (steps.size() > 1) linked_.record(documents(), std::move(steps));
        draftsChanged();
    }
    Status checkout(unsigned id) {
        if (!current_.doc.editable()) return fail(current_.doc.readOnlyReason());
        if (linked_.empty() || !current_.identity) {
            current_.doc.checkout(id);
            return {};
        }
        auto peers = linked_.checkout(documents(), id);
        if (!peers) return fail(peers.error());
        if (*peers) draftsChanged();
        return {};
    }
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
            if (contains(source, file->doc.path) && (changed(*file) || linked_.pending(*file)))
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
            if (contains(path, file->doc.path) && (changed(*file) || linked_.pending(*file)))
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
                if (!file->doc.editable()) return fail(file->doc.readOnlyReason());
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
        auto& doc = current_.doc;
        if (!current_.identity) {
            if (auto status = current_.load(doc.path, true); !status) return status;
        } else {
            OpenFile incoming;
            incoming.doc.provider = doc.provider;
            if (auto status = incoming.load(doc.path); !status) return status;
            const auto saved = doc.history().saved();
            const bool same = incoming.doc.encode(incoming.doc.original()) == doc.encode(doc.original());
            if (!saved && linked_.pending(current_))
                return fail("Cannot discard one file after linked rename history expired");
            if (saved)
                if (auto result = linked_.checkout(documents(), saved); !result) return fail(result.error());
            if (!saved || !same) {
                incoming.doc.readOnly = doc.readOnly;
                current_ = std::move(incoming);
            }
        }
        draftsChanged();
        return {};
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
        fresh.doc.provider = current_.doc.provider;
        auto& next = it == recent_.end() ? fresh : *it;
        if (!changed(next) && !linked_.pending(next)) {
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
        Path failed;
        return write(false, failed);
    }
    Status saveAll(Path& failed, ProjectChanges::Progress progress = nullptr, void* context = nullptr) {
        return write(true, failed, progress, context);
    }
};
}
