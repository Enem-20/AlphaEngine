#pragma once
#include "EditorProject.hpp"

#include "ScriptInspector.hpp"
#include "Project.hpp"
#include <Alpha/Engine/LuaUI.hpp>

namespace Editor {

class LuaSources {
    struct File {
        std::filesystem::path path;
        std::filesystem::file_time_type stamp;
        std::string draft;
        bool editing{};
        std::string material;
        bool operator==(const File&) const = default;
    };
    std::vector<File> current_, pending_;

  public:
    void add(const std::filesystem::path& path, const CodeDocument& doc, bool optional = false, const std::string& material = {}) {
        std::error_code ec;
        const bool editing = doc.path == path && doc.dirty();
        auto stamp = std::filesystem::last_write_time(path, ec);
        if (!editing && optional && ec == std::errc::no_such_file_or_directory)
            return;
        pending_.push_back({path, stamp, editing ? doc.text : std::string{}, editing, material});
    }
    bool changed() {
        const bool different = pending_ != current_;
        pending_.swap(current_);
        pending_.clear();
        return different;
    }
    bool empty() const { return current_.empty(); }
    Status load(auto&& open) const {
        for (const auto& file : current_) {
            auto invoke = [&](const auto& source) {
                if constexpr (requires { open(source, file.material); })
                    return open(source, file.material);
                else
                    return open(source);
            };
            auto result = [&]() -> Status {
                if (file.editing)
                    return invoke(file.draft);
                auto bytes = readDocumentFile(file.path);
                if (!bytes)
                    return fail(bytes.error());
                return invoke(*bytes);
            }();
            if (!result)
                return fail(file.path.filename().string() + " - " + result.error());
        }
        return {};
    }
};

class ScenePreview {
    struct Quad {
        Box box;
        unsigned rgb;
        const UI::Brush* material{};
        UI::Pixels area{};
        unsigned alpha{};
    };
    struct Capture {
        std::vector<Quad>& quads;
        bool operator()(int x, int y, int w, int h, unsigned rgb) {
            if (quads.size() >= 8192)
                return false;
            quads.push_back({{x, y, w, h}, rgb});
            return true;
        }
        bool paint(const UI::Brush& brush, UI::Pixels area, UI::Pixels crop, unsigned rgba) {
            if (quads.size() >= 8192 || !materialPath(brush.material))
                return false;
            quads.push_back({{crop.x, crop.y, crop.width, crop.height}, rgba >> 8, &brush, area, rgba & 255});
            return true;
        }
    };
    struct Page {
        UI::GameCanvas canvas;
        std::vector<std::unique_ptr<UI::LuaScreen>> screens;
        std::vector<Quad> quads;
        int width{}, height{};
        Status layout(Box view) {
            if (width == view.w && height == view.h)
                return {};
            std::vector<Quad> next;
            auto result = canvas.frame(view.w, view.h, {}, Capture{next});
            if (result) {
                quads.swap(next);
                width = view.w;
                height = view.h;
            }
            return result;
        }
    };
    LuaSources files_;
    std::unique_ptr<Page> page_;
    std::string scene_;

  public:
    std::string error;
    void refresh(const Scene& scene, const CodeDocument& doc, Box view) {
#if !ALPHA_NO_SCENE_LUA
        if (!Editor::project.lua) return;
        const std::filesystem::path src = Editor::project.root / "src";
        files_.add(src / "ui.lua", doc, true);
        for (const auto& obj : scene.objects)
            for (const auto& component : obj.components)
                if (component.type.starts_with("UI/"))
                    files_.add(src / "ui" / component.type.substr(3), doc, false, component.material);
        if (!files_.changed())
            return;
        if (scene_ != scene.name || files_.empty())
            page_.reset();
        scene_ = scene.name;
        error.clear();
        if (files_.empty())
            return;
        auto page = std::make_unique<Page>();
        auto status = files_.load([&](const auto& code, const auto& material) -> Status {
            auto& screen = page->screens.emplace_back(std::make_unique<UI::LuaScreen>(page->canvas));
            if (auto result = screen->setMaterial(material.c_str()); !result)
                return result;
            return screen->open(code.data(), unsigned(code.size()));
        });
        if (status)
            status = page->layout(view);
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
        preview.refresh(scene, draft, view);
        if (!preview.page_ || preview.page_->quads.empty())
            return fail("Missing HUD preview " + preview.error);
        auto* original = preview.page_.get();
        draft.text = "ui:mount(";
        preview.refresh(scene, draft, view);
        if (preview.error.empty() || original != preview.page_.get())
            return fail("Lost preview on Lua error");
        draft.text = "ui:mount(Canvas{Button{text='Play'}})";
        preview.refresh(scene, draft, view);
        if (!preview.error.empty() || !preview.page_)
            return fail("Cannot recover preview");
#endif
        return {};
    }
    void draw(GameFrame& frame, Box view, auto&& available) {
        if (!page_)
            return;
        if (auto status = page_->layout(view); !status) {
            error = status.error();
            return;
        }
        UI::PanelPainter painter{frame, view.x, view.y};
        for (const auto& quad : page_->quads) {
            auto [x, y, w, h] = quad.box;
            bool ok = quad.material && available(quad.material->material)
                          ? painter.paint(*quad.material, quad.area, {x, y, w, h}, quad.rgb << 8 | quad.alpha)
                          : painter(x, y, w, h, quad.rgb);
            if (!ok) {
                error = "UI preview exceeds the draw budget";
                break;
            }
        }
    }
};
}
