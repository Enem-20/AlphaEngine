#pragma once

#include "ScenePreview.hpp"
#include "PlayApi.hpp"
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
    float scale_{1};
    bool live_{}, described_{};
    std::vector<UI::Pixels> occurrences_, clips_;
    struct Region {
        UI::Pixels box;
        unsigned id;
        bool selected{};
    };
    std::vector<Region> regions_;
    std::vector<unsigned> owners_;
    unsigned occurrence_{}, picked_{};
    int pickedX_{}, pickedY_{};
    void describe(const PreviewContext& context) {
        if (described_ || context.descriptions.empty()) return;
        for (auto& role : context.descriptions) {
            auto found = ids_.find(role.name);
            if (found == ids_.end() || !found->second) continue;
            auto& item = items_[found->second - 1];
            item.components = role.type;
            item.interactive = role.type == "Button";
        }
        described_ = true;
    }
    std::map<std::string, unsigned, std::less<>> ids_;

    std::vector<unsigned> runtimeParents_;
    bool within(unsigned id, unsigned root) const {
        size_t depth = 0;
        while (id && id != root) {
            if (++depth > items_.size()) return false;
            if (!layout_[names_[id - 1]].visible) return false;
            id = live_ && runtimeParents_[id] ? runtimeParents_[id] : items_[id - 1].parent;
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
        layout_.each([&](std::string_view key, const UI::WidgetSpec& spec) {
            names_.emplace_back(key);
            auto id = unsigned(names_.size());
            ids_.emplace(names_.back(), id);
            bool button = spec.normal != spec.pressed || spec.normal != spec.highlighted;
            auto kind = spec.arrangement.kind == UI::Arrangement::Horizontal ? "Row"
                        : spec.arrangement.kind == UI::Arrangement::Cells ? "Grid"
                        : spec.arrangement.kind == UI::Arrangement::Wrap ? "Flow"
                        : spec.group             ? "Group"
                        : spec.separator       ? "Separator"
                        : button               ? "Button"
                        : !spec.text.empty()   ? "Label"
                        : !spec.sprite.empty() ? "Image"
                                               : "Panel";
            items_.push_back({id,
                              ids_[spec.parent],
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
        if (!live_ && width_ == view.w && height_ == view.h) return {};
        live_ = false;
        scale_ = layout_.scale();
        width_ = view.w;
        height_ = view.h;
        clips_.resize(items_.size());
        unsigned index = 0;
        layout_.visit({0, 0, width_, height_}, scale_, [&](const auto&, auto rect, auto clip) {
            auto& item = items_[index];
            item.area = {rect.x, rect.y, rect.w, rect.h};
            clips_[index++] = clip;
            item.visible = item.area.intersect(clip);
        }, true);
        return {};
    }
    void select(unsigned id) {
        occurrence_ = 0;
        if (id != picked_) picked_ = 0;
        occurrences_.clear();
    }
    unsigned count() const { return unsigned(occurrences_.size()); }
    unsigned current() const { return occurrence_; }
    void step(int delta) {
        if (count()) occurrence_ = (int(occurrence_) + int(count()) + delta) % int(count());
    }
    void projectBounds(Box view, const PreviewContext& context, int x, int y, unsigned root) {
        describe(context);
        live_ = true;
        UI::Pixels clip{0, 0, view.w, view.h};
        for (auto& item : items_)
            item.visible = {};
        occurrences_.clear();
        runtimeParents_.assign(items_.size() + 1, 0);
        regions_.clear();
        owners_.clear();
        for (auto& span : context.spans) {
            if (span.region >= context.regions.size() || span.first >= span.end) continue;
            if (owners_.size() < span.end) owners_.resize(span.end);
            std::fill(owners_.begin() + span.first, owners_.begin() + span.end, span.region + 1);
        }
        for (auto& region : context.regions) {
            if (root) regions_.push_back({});
            auto it = ids_.find(region.name);
            if (it == ids_.end() || !it->second) continue;
            auto& item = items_[it->second - 1];
            if (region.parent && region.parent <= context.regions.size()) {
                auto parent = ids_.find(context.regions[region.parent - 1].name);
                if (parent != ids_.end()) runtimeParents_[item.id] = parent->second;
            }
            UI::Pixels box{region.x - view.x, region.y - view.y, region.width, region.height};
            if (root) regions_.back() = {box, item.id};
            if (item.id == root) {
                if (std::ranges::none_of(occurrences_, [&](auto r) {
                        return r.x == box.x && r.y == box.y && r.width == box.width && r.height == box.height;
                    }))
                    occurrences_.push_back(box);
                scale_ = region.scale;
                continue;
            }
            auto r = item.visible;
            if (x >= r.x && y >= r.y && x < r.x + r.width && y < r.y + r.height) continue;
            item.area = box;
            item.visible = root ? box : box.intersect(clip);
            if (!root) scale_ = region.scale;
        }
        if (root && !count()) {
            for (const auto& region : context.regions) {
                auto it = ids_.find(region.name);
                if (it == ids_.end() || !within(it->second, root)) continue;
                scale_ = region.scale;
                auto area = layout_.place(names_[root - 1], {0, 0, view.w, view.h}, scale_);
                occurrences_.push_back({area.x, area.y, area.w, area.h});
                break;
            }
        }
        if (root && count()) {
            resolvePick(root, view);
            occurrence_ = std::min(occurrence_, count() - 1);
            auto& item = items_[root - 1];
            item.area = occurrences_[occurrence_];
            item.visible = item.area;
        }
    }
    void remember(unsigned id, Box view) {
        picked_ = id;
        auto* item = find(id);
        if (item && live_) {
            pickedY_ = item->area.y + view.y;
            pickedX_ = item->area.x + view.x;
        }
    }
    void resolvePick(unsigned root, Box view) {
        if (root && picked_ == root) {
            for (unsigned i = 0; i < count(); ++i)
                if (occurrences_[i].y + view.y == pickedY_ && occurrences_[i].x + view.x == pickedX_)
                    occurrence_ = i;
            picked_ = 0;
        }
    }
    void collect(unsigned root) {
        auto box = items_[root - 1].area;
        for (auto& region : regions_) {
            auto r = region.box;
            region.selected = region.id && within(region.id, root) &&
                (region.id != root || (r.x == box.x && r.y == box.y && r.width == box.width &&
                                        r.height == box.height));
            if (region.selected && count() > 1 && region.id != root)
                region.selected = !r.intersect(box).empty();
        }
    }
    bool contains(const auto& command, Box view, unsigned index) const {
        if (index < owners_.size() && owners_[index]) return regions_[owners_[index] - 1].selected;
        auto a = command.points[0], b = command.points[2];
        int x = (a.x + b.x) / 2 - view.x, y = (a.y + b.y) / 2 - view.y;
        const Region* owner = nullptr;
        for (auto& region : regions_) {
            auto r = region.box;
            if (x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height &&
                std::abs(b.x - a.x) <= r.width + 1 && std::abs(b.y - a.y) <= r.height + 1 &&
                (!owner || int64_t(r.width) * r.height <= int64_t(owner->box.width) * owner->box.height))
                owner = &region;
        }
        return owner && owner->selected;
    }
    float scale() const { return scale_; }
    const auto& items() const { return items_; }
    const Page::Widget* find(unsigned id) const {
        return id && id <= items_.size() ? &items_[id - 1] : nullptr;
    }
    const Page::Widget* hit(int x, int y, unsigned root, bool controls = false) const {
        for (auto i = items_.rbegin(); i != items_.rend(); ++i) {
            auto r = root && !live_ ? i->area : i->visible;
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
        auto clip = root ? UI::WidgetCanvas::commandBounds : UI::WidgetArea{view.x, view.y, view.w, view.h};
        UI::WidgetCanvas canvas(frame, clip, font_);
        for (const auto& item : items_) {
            if (!within(item.id, root)) continue;
            auto& spec = layout_[names_[item.id - 1]];
            auto a = item.area;
            UI::WidgetArea rect{view.x + a.x, view.y + a.y, a.width, a.height};
            const auto tint = item.id != over_ ? spec.normal : held_ == over_ ? spec.pressed : spec.highlighted;
            canvas.area = clip;
            if (!root && item.id <= clips_.size()) {
                const auto bounds = clips_[item.id - 1];
                canvas.area = {view.x + bounds.x, view.y + bounds.y, bounds.width, bounds.height};
            }
            canvas.widget(spec, rect, layout_.scale(), tint);
        }
        return canvas.ok ? Status{} : fail("UI preview draw failed");
    }
};
}
