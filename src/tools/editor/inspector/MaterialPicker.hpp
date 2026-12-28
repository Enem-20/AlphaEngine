#pragma once
#include "EditorProject.hpp"

#include "Project.hpp"
#include "Surface.hpp"

namespace Editor {
class MaterialPicker {
    std::vector<std::string> choices_;
    std::string component_;
    int first_{};
    bool open_{};

    static std::string label(const std::string& key) {
        auto path = std::filesystem::path(key).lexically_relative("materials");
        if (path.parent_path().empty()) return path.filename().string();
        return path.filename().string() + "   " + path.parent_path().generic_string();
    }
    void scan() {
        namespace fs = std::filesystem;
        choices_.clear();
        const fs::path assets = Editor::project.root / "assets";
        auto root = assets / "materials";
        std::error_code ec;
        if (fs::is_symlink(root, ec))
            return;
        for (fs::recursive_directory_iterator i(root, ec), end; !ec && i != end; i.increment(ec)) {
            if (i->path().extension() != ".mat" || i->is_symlink(ec) || !i->is_regular_file(ec))
                continue;
            auto key = i->path().lexically_relative(assets).generic_string();
            if (materialPath(key))
                choices_.push_back(std::move(key));
        }
        std::ranges::sort(choices_);
    }
    std::string* target(Object& o) {
        if (component_.empty())
            return o.renderable() ? &o.material : nullptr;
        auto it = std::ranges::find(o.components, component_, &Alpha::Engine::Levels::Component::type);
        return it == o.components.end() ? nullptr : &it->material;
    }

  public:
    bool create{};
    bool active() const { return open_; }
    std::filesystem::path requested;
    void close() {
        open_ = false;
        create = false;
        component_.clear();
        requested.clear();
    }
    bool assign(Document& doc, const std::string& key) {
        auto* obj = doc.edit.object();
        auto* field = obj ? target(*obj) : nullptr;
        if (!field || !materialPath(key))
            return false;
        if (*field != key) {
            doc.store((key.empty() ? "Clear material on " : "Set material on ") +
                      (component_.empty() ? obj->name : component_));
            *field = key;
        }
        close();
        return true;
    }
    void field(Surface& ui, int x, int y, int w, const std::string& key, bool edit,
               std::string_view component = {}) {
        ui.text({x, y, 72, 24}, "Material", Palette::secondary);
        auto name = key.empty() ? "None" : label(key);
        if (ui.button({x + 74, y, w - 121, 24}, name, false, edit)) {
            component_ = component;
            scan();
            first_ = 0;
            open_ = true;
        }
        if (ui.button({x + w - 45, y, 45, 24}, "Edit", false, edit && !key.empty()))
            requested = std::filesystem::path("assets") / key;
    }
    bool draw(Surface& ui, Document& doc, int x, int w, bool edit) {
        if (!open_)
            return false;
        auto* current = target(*doc.edit.object());
        if (!edit || !current) {
            close();
            return false;
        }
        ui.text({x, 148, w - 78, 26}, component_.starts_with("UI/") ? "UI Material" : "Material");
        if (ui.button({x + w - 74, 148, 74, 26}, "Cancel")) {
            close();
            return true;
        }
        if (ui.button({x, 182, w / 2 - 2, 25}, "None", current->empty())) {
            assign(doc, {});
            return true;
        }
        if (ui.button({x + w / 2, 182, w / 2, 25}, "+ New")) {
            create = true;
            open_ = false;
            return true;
        }
        if (choices_.empty())
            ui.text({x, 219, w, 24}, "No .mat files in assets/materials", Palette::muted);
        int rows = std::max(1, (ui.height - 278) / 28);
        int count = int(choices_.size());
        first_ += ui.scroll({x, 215, w, rows * 28});
        first_ = std::clamp(first_, 0, std::max(0, count - rows));
        for (int i = first_; i < std::min(count, first_ + rows); ++i) {
            const auto& name = choices_[i];
            if (ui.button({x, 216 + (i - first_) * 28, w, 26}, label(name), name == *current)) {
                assign(doc, name);
                return true;
            }
        }
        if (count > rows) {
            if (ui.button({x, ui.height - 56, 65, 24}, "Prev", false, first_ > 0))
                first_ = std::max(first_ - rows, 0);
            if (ui.button({x + w - 65, ui.height - 56, 65, 24}, "Next", false, first_ + rows < count))
                first_ = std::min(first_ + rows, count - rows);
        }
        return true;
    }
};
}
