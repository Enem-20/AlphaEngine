#pragma once
#include "EditorProject.hpp"

#include "SourceFiles.hpp"
#include "Project.hpp"
#include <Alpha/Engine/Authoring/CanvasPreview.hpp>

namespace Editor {

class PreviewSources {
    struct Entry {
        std::filesystem::path path;
        std::string material;
    };
    std::vector<Entry> entries_;
    std::uint64_t revision_{};
    int page_{-1};
public:
    void collect(SourceFiles& files, const Scene& scene, const DraftSource auto& doc,
                 std::uint64_t revision, int page) {
        const auto src = Editor::project.root / "src";
        if (page < 0 || page != page_ || revision != revision_) {
            entries_.clear();
            for (const auto& obj : scene.objects)
                for (const auto& component : obj.components)
                    if (component.type.starts_with("UI/"))
                        entries_.push_back({src / "ui" / component.type.substr(3), component.material});
            revision_ = revision;
            page_ = page;
        }
        files.add(src / "ui.lua", doc, true);
        for (const auto& item : entries_) files.add(item.path, doc, false, item.material);
    }
};

class ScenePreview {
    using Page = Authoring::CanvasPreview;
    SourceFiles files_;
    PreviewSources sources_;
    std::unique_ptr<Page> page_;
    std::string scene_;

  public:
    std::string error;
    void refresh(const Scene& scene, const DraftSource auto& doc, Box view, std::uint64_t revision, int pageIndex) {
#if !ALPHA_NO_SCENE_LUA
        if (!Editor::project.lua) return;
        sources_.collect(files_, scene, doc, revision, pageIndex);
        if (!files_.changed() && scene_ == scene.name)
            return;
        if (scene_ != scene.name || files_.empty())
            page_.reset();
        scene_ = scene.name;
        error.clear();
        if (files_.empty())
            return;
        auto page = std::make_unique<Page>();
        auto status = files_.load(doc, [&](const auto& code, const auto& material) -> Status {
            return page->open(code, material);
        });
        if (status)
            status = page->prepare(view);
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
        if (!preview.page_ || preview.page_->empty())
            return fail("Missing HUD preview " + preview.error);
        auto* original = preview.page_.get();
        draft.anchor = 0;
        draft.cursor = draft.text.size();
        draft.replace("ui:mount(");
        preview.refresh(scene, draft, view, 0, 0);
        if (preview.error.empty() || original != preview.page_.get())
            return fail("Lost preview on Lua error");
        draft.undo();
        preview.refresh(scene, draft, view, 0, 0);
        if (!preview.error.empty() || !preview.page_) return fail("Cannot undo HUD changes");
        draft.anchor = 0;
        draft.cursor = draft.text.size();
        draft.replace("ui:mount(Canvas{Button{text='Play'}})");
        preview.refresh(scene, draft, view, 0, 0);
        if (!preview.error.empty() || !preview.page_)
            return fail("Cannot recover preview");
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
        if (!page_)
            return;
        if (auto status = page_->draw(frame, view, available); !status)
            error = status.error();
    }
};
}
