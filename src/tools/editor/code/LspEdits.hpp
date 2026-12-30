#pragma once

#include "DocumentSession.hpp"
#include "LspServers.hpp"
#include "LspChange.hpp"
#include <map>
#include <optional>
#include <span>

namespace Editor {
class LspEdits {
    using Path = std::filesystem::path;
    using Edits = LspChange::Edits;
    using Position = LinkedHistory::Position;

    struct Patch {
        OpenFile* file{};
        LspChange plan;

        Status prepare(OpenFile& target, Edits& edits, std::string_view oldName) {
            file = &target;
            auto& doc = target.doc;
            plan.cursor = doc.cursor;
            plan.anchor = doc.anchor;
            return plan.prepare(doc.text, edits, oldName);
        }
        LinkedHistory::Step commit(bool linked, std::string_view label) {
            auto& doc = file->doc;
            const LinkedHistory::Revision before{doc.history().head(), {doc.cursor, doc.anchor}};
            doc.commit(std::move(plan.change), std::string(label));
            const Position position{plan.cursor, plan.anchor};
            position.restore(doc);
            return {linked ? file->pin() : nullptr, before, {doc.history().head(), position}};
        }
    };

  public:
    enum class Operation { Rename, Indexed, Fix, Format };
    Status apply(DocumentSession& session, const Path& root, std::span<const LspEdit> edits,
                 std::string_view oldName = {}, bool (*editable)(const Path&) = nullptr,
                 Operation operation = Operation::Rename) {
        if (edits.empty() || edits.size() > 16384) return fail("Invalid number of edits");
        std::error_code error;
        const auto base = std::filesystem::canonical(root, error);
        if (error) return fail("Cannot locate project directory");
        std::map<Path, Edits> files;
        for (const auto& edit : edits) {
            if (edit.path.empty()) return fail("Missing source path");
            const auto path = (base / edit.path).lexically_normal();
            files[path].push_back(&edit);
        }
        std::map<Path, OpenFile*> opened;
        session.eachOpen([&](OpenFile& file) { opened.emplace(file.doc.path, &file); });
        std::map<Path, OpenFile> fresh;
        std::vector<Patch> patches;
        for (auto& [path, changes] : files) {
            const auto name = path.filename().string();
            const bool asset = operation == Operation::Indexed &&
                               (path.extension() == ".json" || path.extension() == ".mat");
            if ((!asset && lspLanguage(path) == LspLanguage::None) || !ProjectChanges::inside(base, path))
                return fail("Expected a project source file: " + name);
            if (!session.permits(path) || (editable && !editable(path)) || !session.current().storage().editable(path))
                return fail("Cannot edit a read-only file: " + name);
            auto found = opened.find(path);
            OpenFile* file;
            if (found == opened.end()) {
                file = &fresh[path];
                file->doc.provider = session.current().provider;
                if (auto result = file->load(path); !result) return fail(name + ": " + result.error());
            } else {
                file = found->second;
                if (file->doc.readOnly) return fail("Cannot edit a read-only file: " + name);
                const auto disk = session.current().storage().read(path);
                if (!disk || *disk != file->doc.encode(file->doc.original()))
                    return fail("File changed on disk: " + name);
            }
            Patch patch;
            if (auto result = patch.prepare(*file, changes, oldName); !result)
                return fail(name + ": " + result.error());
            if (!patch.plan.change.empty()) patches.push_back(std::move(patch));
        }
        if (patches.empty()) return {};
        LinkedHistory::Steps group;
        auto label = operation == Operation::Fix ? "Quick fix" :
                     operation == Operation::Format ? "Format document" : "Rename symbol";
        for (auto& patch : patches) group.push_back(patch.commit(patches.size() > 1, label));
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
