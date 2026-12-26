#pragma once

#include "ScenePreview.hpp"
#include <Alpha/Engine/WidgetCanvas.hpp>

namespace Editor {
class PanelStage {
    using Page = Authoring::CanvasPreview;
    UI::WidgetLayout layout_;
    UI::BitmapFont font_;
    std::vector<Page::Widget> items_;
    std::vector<std::string> names_;
    unsigned over_{}, held_{}, clicked_{};
    int width_{}, height_{};

    bool within(unsigned id, unsigned root) const {
        while (id && id != root) {
            if (!layout_[names_[id - 1]].visible) return false;
            id = items_[id - 1].parent;
        }
        return id == root;
    }

  public:
    Status open(const std::string& text) {
        if (!layout_.load(text)) return fail("Invalid UI layout");
        auto file = readDocumentFile(project.bin / "assets/ui/FiraSans.fnt");
        if (!file) return fail(file.error());
        auto font = UI::BitmapFont::parse("ui/FiraSans.fnt", *file);
        if (!font) return fail(font.error());
        font_ = std::move(*font);
        std::map<std::string, unsigned> ids;
        layout_.each([&](std::string_view key, const UI::WidgetSpec& spec) {
            names_.emplace_back(key);
            auto id = unsigned(names_.size());
            ids.emplace(names_.back(), id);
            bool button = spec.normal != spec.pressed || spec.normal != spec.highlighted;
            auto kind = button                 ? "Button"
                        : !spec.text.empty()   ? "Label"
                        : !spec.sprite.empty() ? "Image"
                                               : "Panel";
            items_.push_back({id,
                              ids[spec.parent],
                              0,
                              {},
                              {},
                              0,
                              std::string(kind) + (spec.visible ? "" : " (hidden)"),
                              names_.back(),
                              button});
        });
        return {};
    }
    Status prepare(Box view) {
        if (width_ == view.w && height_ == view.h) return {};
        width_ = view.w;
        height_ = view.h;
        UI::Pixels clip{0, 0, width_, height_};
        for (auto& item : items_) {
            auto rect = layout_.place(names_[item.id - 1], {0, 0, width_, height_}, layout_.scale());
            item.area = {rect.x, rect.y, rect.w, rect.h};
            item.visible = item.area.intersect(clip);
        }
        return {};
    }
    const auto& items() const { return items_; }
    const Page::Widget* find(unsigned id) const { return id && id <= items_.size() ? &items_[id - 1] : nullptr; }
    const Page::Widget* hit(int x, int y, unsigned root, bool controls = false) const {
        for (auto i = items_.rbegin(); i != items_.rend(); ++i) {
            auto r = i->visible;
            if (controls && !i->interactive) continue;
            if (x >= r.x && y >= r.y && x < r.x + r.width && y < r.y + r.height && within(i->id, root))
                return &*i;
        }
        return nullptr;
    }
    unsigned clicked() const { return clicked_; }
    Status test(Box, Page::Pointer p, float, unsigned root) {
        auto* hover = hit(p.x, p.y, root, true);
        over_ = hover ? hover->id : 0;
        if (p.pressed) held_ = over_;
        clicked_ = p.released && held_ == over_ ? held_ : 0;
        if (!p.down || p.released) held_ = 0;
        return {};
    }
    Status draw(GameFrame& frame, Box view, auto&&, unsigned root) {
        UI::WidgetCanvas canvas(frame, {view.x, view.y, view.w, view.h}, font_);
        for (const auto& item : items_) {
            if (!within(item.id, root)) continue;
            auto& spec = layout_[names_[item.id - 1]];
            auto a = item.area;
            UI::WidgetArea rect{view.x + a.x, view.y + a.y, a.width, a.height};
            if (!spec.sprite.empty() || (spec.text.empty() && spec.color != 0xffffffff)) {
                const auto tint = item.id != over_ ? spec.normal
                                  : held_ == over_ ? spec.pressed
                                                   : spec.highlighted;
                if (!spec.visible) {
                    auto shown = spec;
                    shown.visible = true;
                    canvas.background(rect, shown, layout_.scale(), tint);
                } else
                    canvas.background(rect, spec, layout_.scale(), tint);
            }
            if (!spec.text.empty()) canvas.label(rect, spec, spec.text, layout_.scale());
        }
        return canvas.ok ? Status{} : fail("UI preview draw failed");
    }
};
}
