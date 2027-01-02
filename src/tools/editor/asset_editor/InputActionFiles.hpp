#pragma once

#include "InputActions.hpp"
#include "StudioFiles.hpp"

namespace Editor {
class InputActionFiles {
    using Path = std::filesystem::path;
    using Status = Alpha::Engine::Status;
    using Kind = ProjectChange::Kind;
    Path root_;
    StudioFiles* files_{};
    std::vector<ProjectChange> filesToSave_;

public:
    Path editPath() const {
        for (const auto& file : filesToSave_)
            if (file.kind == Kind::Edit) return file.path;
        return {};
    }
    Status open(const Path& root, const Path& path, StudioFiles& files, InputActions& model) {
        using Alpha::Engine::fail;
        namespace fs = std::filesystem;
        if (!path.empty() && path != root / InputActions::source) return fail("Open game.inputs.json");
        root_ = root;
        files_ = &files;
        filesToSave_.clear();
        for (auto name : {InputActions::source, InputActions::output}) {
            auto& item = filesToSave_.emplace_back();
            item.path = root / name;
            if (auto s = files.check(item.path); !s) return s;
            std::error_code ec;
            if (fs::symlink_status(item.path,ec).type() == fs::file_type::not_found) {
                item.kind = Kind::Create;
                continue;
            }
            if (!ProjectChanges::inside(root,item.path) || fs::file_size(item.path,ec) > (256u << 10))
                return fail("Expected a project input file of at most 256 KiB");
            auto text = files.storage().read(item.path);
            if (!text) return fail(text.error());
            item.before = std::move(*text);
        }
        if (filesToSave_[1].kind == Kind::Edit && !filesToSave_[1].before.starts_with(InputActions::signature))
            return fail("src/GameInputActions.hpp already contains project code");
        if (filesToSave_[0].kind == Kind::Edit) {
            auto map = InputActions::decode(filesToSave_[0].before);
            if (!map) return fail(map.error());
            model = std::move(*map);
        } else model = InputActions::defaults();
        return {};
    }
    Status save(const InputActions& model) {
        using Alpha::Engine::fail;
        auto document = model.encode();
        if (!document) return fail(document.error());
        auto header = model.header();
        if (!header) return fail(header.error());
        std::error_code ec;
        const auto directory = root_ / "src";
        std::filesystem::create_directory(directory,ec);
        if (ec || std::filesystem::canonical(directory,ec) != directory || ec) return fail("Cannot use project src");
        filesToSave_[0].after = std::move(*document);
        filesToSave_[1].after = std::move(*header);
        if (auto s = files_->commit(root_,filesToSave_); !s) return s;
        for (auto& item : filesToSave_) {
            item.before = std::move(item.after);
            item.kind = Kind::Edit;
        }
        return {};
    }
};
}
