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
    using Position = LinkedHistory::Position;

    struct Patch {
        OpenFile* file{};
        TextChange change;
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
            std::size_t end{}, updated{};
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
                auto value = CodeDocument::normalize(edit->text);
                updated += *first - last;
                auto moved = [&](std::size_t at, std::size_t& mapped) {
                    if (at < *first) return;
                    auto prefix = at < end ? std::min(at - *first, value.size()) : value.size();
                    while (prefix && prefix < value.size() && (value[prefix] & 0xc0) == 0x80) --prefix;
                    mapped = updated + prefix + (at > end ? at - end : 0);
                };
                moved(doc.cursor, position.cursor);
                moved(doc.anchor, position.anchor);
                change.add(source, *first, end - *first, value);
                updated += value.size();
            }
            return {};
        }
        LinkedHistory::Step commit(bool linked) {
            auto& doc = file->doc;
            const LinkedHistory::Revision before{doc.history().head(), {doc.cursor, doc.anchor}};
            doc.commit(std::move(change), "Rename symbol");
            position.restore(doc);
            return {linked ? file->pin() : nullptr, before, {doc.history().head(), position}};
        }
    };

  public:
    Status apply(DocumentSession& session, const Path& root, std::span<const LspEdit> edits,
                 std::string_view oldName = {}, bool (*editable)(const Path&) = nullptr) {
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
            if (editable && !editable(path)) return fail("Cannot rename in a read-only file: " + name);
            auto found = opened.find(path);
            OpenFile* file;
            if (found == opened.end()) {
                file = &fresh[path];
                if (auto result = file->load(path); !result) return fail(name + ": " + result.error());
            } else {
                file = found->second;
                if (file->doc.readOnly) return fail("Cannot rename in a read-only file: " + name);
                const auto disk = readDocumentFile(path);
                if (!disk || *disk != file->doc.encode(file->doc.original()))
                    return fail("File changed on disk: " + name);
            }
            Patch patch;
            if (auto result = patch.prepare(*file, changes, oldName); !result)
                return fail(name + ": " + result.error());
            if (!patch.change.empty()) patches.push_back(std::move(patch));
        }
        if (patches.empty()) return {};
        LinkedHistory::Steps group;
        for (auto& patch : patches) group.push_back(patch.commit(patches.size() > 1));
        for (auto& [path, file] : fresh)
            if (file.doc.dirty()) session.keep(std::move(file));
        session.record(std::move(group));
        return {};
    }

    Status checkout(DocumentSession& session, unsigned id) { return session.checkout(id); }
    Status undo(DocumentSession& session, bool redo = false) {
        return checkout(session, session.current().history().target(redo));
    }
};
}
