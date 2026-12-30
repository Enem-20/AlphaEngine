#pragma once
#include "StudioFiles.hpp"
#include "Surface.hpp"
#include <deque>
#include <optional>

namespace Editor {
// A studio edits a private draft. The file on disk is compared with the opening
// revision before a transaction, including any secondary generated outputs.
template <class T> class StudioDocument {
    using Path = std::filesystem::path;
    std::optional<T> saved_;
    std::deque<T> undo_, redo_;
    bool active_{true}, closing_{};
    std::string message_, original_;
    bool error_{};
    static void push(std::deque<T>& stack, T value) {
        if (stack.size() >= 64) stack.pop_front();
        stack.push_back(std::move(value));
    }
    static Status prepare(const Path& root, const Path& folder) {
        std::error_code ec;
        auto relative = folder.lexically_relative(root);
        if (relative.empty() || *relative.begin() == ".." || folder != folder.lexically_normal() ||
            std::filesystem::weakly_canonical(folder, ec) != folder || ec)
            return fail("Expected a project folder without symbolic links");
        std::filesystem::create_directories(folder, ec);
        return ec ? fail("Cannot create project folder") : Status{};
    }

  public:
    T value{};
    StudioFiles* files{};
    const ProjectFiles& storage() const { return StudioFiles::resolve(files); }
    Path file, root;
    bool active() const { return active_; }
    Path editPath() const { return saved_ ? file : Path{}; }
    bool dirty() const { return !saved_ || *saved_ != value; }
    Status open(Path project, Path path, const Path& folder, std::string_view stem, std::string_view extension,
                auto&& parse, std::string_view companion = {}) {
        root = std::move(project);
        std::error_code ec;
        if (path.empty()) {
            for (int i = 1; i <= 1000; ++i) {
                auto name = std::string(stem) + std::to_string(i);
                if (!companion.empty() &&
                    (std::filesystem::exists(root / folder / (name + std::string(companion)), ec) || ec))
                    continue;
                file = root / folder / (name + std::string(extension));
                if (!std::filesystem::exists(file, ec) && !ec) return {};
            }
            return fail("Cannot find a free name for the new asset");
        }
        if (!ProjectChanges::inside(root, path) || std::filesystem::file_size(path, ec) > 1024 * 1024 || ec)
            return fail("Expected a project file up to 1 MiB");
        auto bytes = storage().read(path);
        if (!bytes) return fail(bytes.error());
        if (bytes->size() > 1024 * 1024) return fail("Expected a project file up to 1 MiB");
        auto result = parse(*bytes);
        if (!result) return fail(result.error());
        file = std::move(path);
        storage().preview(file);
        original_ = std::move(*bytes);
        value = std::move(*result);
        saved_ = value;
        return {};
    }
    void checkpoint() {
        if (undo_.empty() || undo_.back() != value) push(undo_, value);
        redo_.clear();
        message_.clear();
    }
    bool undo(bool redo = false) {
        auto& from = redo ? redo_ : undo_;
        if (from.empty()) return false;
        push(redo ? undo_ : redo_, std::move(value));
        value = std::move(from.back());
        from.pop_back();
        message_.clear();
        return true;
    }
    Status commit(Result<std::string> bytes, std::vector<ProjectChange> extra = {}) {
        if (!bytes) return fail(bytes.error());
        ProjectChange update;
        update.path = file;
        if (!saved_) update.kind = ProjectChange::Kind::Create;
        update.before = original_;
        update.after = std::move(*bytes);
        extra.emplace_back(std::move(update));
        for (const auto& change : extra)
            if (auto s = prepare(root, change.path.parent_path()); !s) return s;
        if (auto s = files ? files->commit(root, extra) : ProjectChanges::commit(root, extra); !s) return s;
        original_ = std::move(extra.back().after);
        saved_ = value;
        return {};
    }
    void notice(std::string text) {
        message_ = std::move(text);
        error_ = false;
    }
    void error(std::string text) {
        message_ = std::move(text);
        error_ = true;
    }
    bool chrome(Surface& ui, Window* window, std::string_view title, auto&& save, auto&& reset, bool background = true) {
        auto key = [&](Key k) { return window && window->isKeyPressed(k); };
        if (background || closing_) ui.fill({0, 0, ui.width, ui.height}, Palette::background);
        ui.fill({0, 0, ui.width, 44}, Palette::panel);
        ui.text({14, 7, 145, 30}, title, Palette::heading);
        const bool close = ui.button({ui.width - 86, 8, 76, 28}, "Close") || key(Key::Escape);
        if (close) {
            if (dirty())
                closing_ = !closing_;
            else
                active_ = false;
        }
        const bool write = ui.button({160, 8, 68, 28}, "Save", dirty()) || (ui.gestures.control && key(Key::S));
        if (write) {
            auto result = save();
            error_ = !result;
            message_ = result ? "Saved " + file.lexically_relative(root).generic_string() : result.error();
            if (result && closing_) active_ = false;
        }
        if (closing_) {
            ui.text({246, 8, 185, 28}, "Unsaved changes", Palette::warning);
            if (ui.button({435, 8, 85, 28}, "Discard")) active_ = false;
            if (ui.button({529, 8, 85, 28}, "Cancel")) closing_ = false;
        } else {
            bool back = ui.button({235, 8, 64, 28}, "Undo", false, !undo_.empty());
            bool next = ui.button({305, 8, 64, 28}, "Redo", false, !redo_.empty());
            if (ui.gestures.control && key(Key::Z)) (ui.gestures.shift ? next : back) = true;
            if (ui.gestures.control && key(Key::Y)) next = true;
            if ((back || next) && undo(next)) reset();
            ui.text({385, 7, ui.width - 480, 30}, file.filename().string() + (dirty() ? " *" : ""));
        }
        if (!message_.empty())
            ui.text({12, ui.height - 30, ui.width - 24, 26}, message_, error_ ? Palette::error : Palette::success);
        return active_ && !closing_;
    }
};
} // namespace Editor
