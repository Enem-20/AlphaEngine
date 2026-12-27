#pragma once
#include "EditorProject.hpp"

#include "SourceFiles.hpp"
#include "StyleAssets.hpp"
#include "Surface.hpp"
#include "Project.hpp"
#include <Alpha/Engine/Authoring/CanvasPreview.hpp>

namespace Editor {

struct PreviewSource {
    int owner{};
    std::string type;
    std::filesystem::path path;
    std::string material;
};
class PreviewSources {
    std::vector<PreviewSource> entries_;
    PreviewSource hud_{0, {}, Editor::project.root / "src/ui.lua", {}};

  public:
    const PreviewSource& at(unsigned index, size_t count) const {
        if (count > entries_.size()) {
            if (index == 0) return hud_;
            --index;
        }
        return entries_[index];
    }

  private:
    std::uint64_t revision_{};
    int page_{-1};

  public:
    void collect(SourceFiles& files, const Scene& scene, const DraftSource auto& doc, std::uint64_t revision,
                 int page) {
        const auto src = Editor::project.root / "src";
        if (page < 0 || page != page_ || revision != revision_) {
            entries_.clear();
            for (const auto& obj : scene.objects)
                for (const auto& component : obj.components)
                    if (component.type.starts_with("UI/"))
                        entries_.push_back(
                            {obj.id, component.type, src / "ui" / component.type.substr(3), component.material});
            revision_ = revision;
            page_ = page;
        }
        if (page >= 0) files.add(src / "ui.lua", doc, true);
        for (const auto& item : entries_) files.add(item.path, doc, false, item.material);
    }
};

class ScenePreview {
    using Page = Authoring::CanvasPreview;
    SourceFiles files_, styles_;
    PreviewSources sources_;
    std::unique_ptr<Page> page_;
    std::string scene_;
    int pageIndex_{-1};
    std::uint64_t revision_{};
    unsigned selected_{};

  public:
    std::string error;
    const Page::Widget* selected() const { return page_ ? page_->find(selected_) : nullptr; }
    int ordinal() const {
        int index = 0;
        const auto* current = selected();
        if (current)
            for (const auto& item : page_->items()) {
                if (item.id == current->id) return index;
                if (item.source == current->source) ++index;
            }
        return -1;
    }
    void clearSelection() { selected_ = 0; }
    const PreviewSource& source(const Page::Widget& item) const {
        return sources_.at(item.source, files_.size());
    }
    bool pick(Box view, int x, int y, auto&& choose) {
        if (!page_ || !error.empty() || !page_->prepare(view)) return false;
        auto* item = page_->hit(x - view.x, y - view.y);
        if (!item) return false;
        choose(source(*item));
        selected_ = item->id;
        return true;
    }
    void outline(Surface& ui, Box view) const {
        if (auto* item = selected()) {
            auto [x, y, w, h] = item->visible;
            ui.outline({view.x + x, view.y + y, w, h}, Palette::handle);
        }
    }
    bool stale(std::uint64_t revision, int page) const { return pageIndex_ != page || revision_ != revision; }
    void refresh(const Scene& scene, const DraftSource auto& doc, Box view, std::uint64_t revision,
                 int pageIndex) {
#if !ALPHA_NO_SCENE_LUA
        if (!Editor::project.lua) return;
        if (stale(revision, pageIndex)) clearSelection();
        revision_ = revision;
        sources_.collect(files_, scene, doc, revision, pageIndex);
        StyleAssets styles;
        const bool filesChanged = files_.changed();
        if (!files_.empty()) {
            styles.scan(project.root / "assets");
            for (auto& key : styles.paths()) styles_.add(project.root / "assets" / key, doc);
        }
        const bool colorsChanged = styles_.changed();
        if (!filesChanged && !colorsChanged && scene_ == scene.name && pageIndex_ == pageIndex) return;
        clearSelection();
        if (scene_ != scene.name || files_.empty() || pageIndex_ != pageIndex) page_.reset();
        pageIndex_ = pageIndex;
        scene_ = scene.name;
        error.clear();
        if (files_.empty()) return;
        auto page = std::make_unique<Page>();
        styles.configure(doc);
        if (auto loaded = styles.populate(*page); !loaded) {
            error = loaded.error();
            return;
        }
        unsigned index = 0;
        auto status = files_.load(doc, [&](const auto& code, const auto& material) -> Status {
            const auto& file = sources_.at(index++, files_.size());
            return file.path.extension() == ".json" ? page->openJson(code, material) : page->open(code, material);
        });
        if (status) status = page->prepare(view);
        if (status)
            page_ = std::move(page);
        else
            error = status.error();
#endif
    }
    static Status check() {
#if !ALPHA_NO_SCENE_LUA
        ScenePreview preview;
        Scene scene{"Test", {}};
        CodeDocument draft;
        draft.path = Editor::project.root / "src/ui.lua";
        draft.text = "ui:mount(Canvas{Label{x=5,y=5,width=80,height=15,text='Test'}})";
        Box view{0, 0, 320, 240};
        preview.refresh(scene, draft, view, 0, 0);
        if (!preview.page_ || preview.page_->empty()) return fail("Missing HUD preview " + preview.error);
        auto* original = preview.page_.get();
        draft.anchor = 0;
        draft.cursor = draft.text.size();
        draft.replace("ui:mount(");
        preview.refresh(scene, draft, view, 0, 0);
        if (preview.error.empty() || original != preview.page_.get()) return fail("Lost preview on Lua error");
        draft.undo();
        preview.refresh(scene, draft, view, 0, 0);
        if (!preview.error.empty() || !preview.page_) return fail("Cannot undo HUD changes");
        draft.anchor = 0;
        draft.cursor = draft.text.size();
        draft.replace("ui:mount(Canvas{Button{text='Play'}})");
        preview.refresh(scene, draft, view, 0, 0);
        if (!preview.error.empty() || !preview.page_) return fail("Cannot recover preview");
        scene.objects.emplace_back().components.emplace_back().type = "UI/missing-preview-check.lua";
        preview.refresh(scene, draft, view, 1, 0);
        if (preview.error.empty()) return fail("Missing preview component change");
        scene.objects.clear();
        preview.refresh(scene, draft, view, 1, 1);
        if (!preview.error.empty()) return fail("Stale preview on scene switch");
#endif
        return {};
    }
    void draw(GameFrame& frame, Box view, auto&& available) {
        if (!page_) return;
        if (auto status = page_->draw(frame, view, available); !status) error = status.error();
    }
};
}
