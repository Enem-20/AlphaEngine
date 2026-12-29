#pragma once
#include "MonoFont.hpp"
#include "Palette.hpp"

#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Engine/UIGroup.hpp>
#include <memory>
#include <utility>
#include <vector>
#include <unordered_set>
#include "EditorMouse.hpp"
#include "DisplayScale.hpp"

namespace Editor {
using namespace Alpha::Engine;

class Surface {
    struct Element {
        UI::RectTransform* rect;
        UI::Image* image;
        UI::Text* label;
    };
    Runtime& runtime_;
    EditorMouse input_;
    std::vector<Element> elements_;
    std::unordered_set<std::uint64_t> owners_;
    unsigned used_{};
    std::uint64_t revision_{};
    std::string failure_;
    Box clip_{};
    int dx_{}, dy_{};
    bool local_{};
    // Keep the existing offsets of fields shared with previously built preview modules.
    CursorShape cursor_{CursorShape::Arrow};
    Element* take(Box area, bool gridText = false) {
        if (local_) {
            area.x += dx_;
            area.y += dy_;
            const int right = std::min(area.x + area.w, clip_.x + clip_.w);
            const int bottom = std::min(area.y + area.h, clip_.y + clip_.h);
            area.x = std::max(area.x, clip_.x);
            area.y = std::max(area.y, clip_.y);
            area.w = right - area.x;
            area.h = bottom - area.y;
        }
        if (!failure_.empty() || area.w <= 0 || area.h <= 0)
            return nullptr;
        if (view_) {
            area.x += view_->x;
            area.y += view_->y;
            const auto& b = view_->clip;
            if (area.x >= b.x + b.w || area.x + area.w <= b.x ||
                area.y >= b.y + b.h || area.y + area.h <= b.y)
                return nullptr;
        }
        if (used_ == elements_.size()) {
            auto built = runtime_.createObject("Editor");
            if (!built) {
                failure_ = built.error();
                return nullptr;
            }
            auto* owner = *built;
            remember(owner->id());
            auto rect = owner->addComponent<UI::RectTransform>();
            auto image = owner->addComponent<UI::Image>();
            auto label = owner->addComponent<UI::Text>();
            if (!rect || !image || !label) {
                failure_ = "Editor requires UI components";
                return nullptr;
            }
            elements_.push_back({*rect, *image, *label});
        }
        auto& node = elements_[used_++];
        const int logicalX = area.x;
        area = pixels(area);
        auto& rect = *node.rect;
        rect.parent = view_ ? view_->root : canvas_;
        rect.visible = true;
        // Adjacent syntax runs must retain the same fractional column origin.
        const float left = gridText ? display_.horizontal(logicalX) : float(area.x);
        rect.x = left - (view_ ? view_->left : 0);
        rect.y = area.y - (view_ ? view_->top : 0);
        rect.width = area.x + area.w - left;
        rect.height = area.h;
        rect.order = 10000 + int(used_);
        return &node;
    }

  public:
    Palette::Colors projectColors{Palette::walnut};
    const Palette::Colors* preset{};
    const Palette::Colors& colors() const { return preset ? *preset : projectColors; }
    unsigned color(unsigned value) const { return colors().resolve(value); }
    PointerState mouse{};
    MouseFrame gestures{};
    int width{}, height{};
    int requestedScale{};
  private:
    DisplayScale display_;
    unsigned firstCommand_{};
    std::uint64_t canvas_{};
    // The main profiler and ECS view exclude controls in detached windows too.
    mutable std::shared_ptr<std::unordered_set<std::uint64_t>> secondary_;
    struct ClipRoot { std::uint64_t id; UI::RectTransform* rect; };
    struct View { std::uint64_t root; Box clip; int x, y, left, top; };
    std::vector<ClipRoot> roots_;
    unsigned usedRoots_{};
    const View* view_{};
    void remember(std::uint64_t id) {
        owners_.insert(id);
        if (canvas_ && secondary_) secondary_->insert(id);
    }
  public:
    int scalePercent() const { return display_.percent(); }
    Box pixels(Box area) const { return display_.pixels(area); }
    explicit Surface(Runtime& runtime) : runtime_(runtime) {}
    static std::uint64_t revision(auto& game) {
        if constexpr (requires { game.sceneRevision(); })
            return game.sceneRevision().value_or(0);
        else
            return 0;
    }
    bool owns(std::uint64_t id) const { return owners_.contains(id) || (secondary_ && secondary_->contains(id)); }
    void inherit(const Surface& main) {
        projectColors = main.projectColors;
        preset = main.preset;
        requestedScale = main.requestedScale;
        if (!main.secondary_) main.secondary_ = std::make_shared<std::unordered_set<std::uint64_t>>();
        if (secondary_ != main.secondary_) {
            secondary_ = main.secondary_;
            secondary_->insert(owners_.begin(), owners_.end());
        }
    }
    Status target(WindowId window) {
        if (canvas_) return {};
        auto root = runtime_.createObject("Editor");
        if (!root) return fail(root.error());
        auto canvas = (*root)->addComponent<UI::Canvas>();
        if (!canvas) {
            (void)runtime_.destroyObject((*root)->id());
            return fail(canvas.error());
        }
        canvas_ = (*root)->id();
        remember(canvas_);
        (*canvas)->window = window;
        return {};
    }
    void reset() {
        if (canvas_ && secondary_)
            for (auto id : owners_) secondary_->erase(id);
        canvas_ = 0;
        owners_.clear();
        elements_.clear();
        roots_.clear();
        usedRoots_ = 0;
        used_ = 0;
        revision_ = revision(runtime_);
    }
    Status release() {
        if (owners_.empty()) return {};
        Status result;
        if (revision_ == revision(runtime_)) {
            for (auto id : owners_) {
                auto status = runtime_.destroyObject(id);
                if (!status && result) result = std::move(status);
            }
        }
        reset();
        return result;
    }
    void begin(Window* window, int minWidth = 1024, int minHeight = 600) {
        cursor_ = CursorShape::Arrow;
        if (revision_ != revision(runtime_))
            reset();
        used_ = 0;
        usedRoots_ = 0;
        firstCommand_ = runtime_.draw().commandCount();
        mouse = window ? window->pointer().value_or(PointerState{}) : PointerState{};
        const int w = mouse.drawableWidth > 0 ? mouse.drawableWidth : window ? int(window->width().value_or(1280)) : 1360;
        const int h = mouse.drawableHeight > 0 ? mouse.drawableHeight : window ? int(window->height().value_or(720)) : 810;
        display_.fit(w, h, requestedScale, minWidth, minHeight);
        width = display_.width();
        height = display_.height();
        display_.logical(mouse);
        gestures = input_.read(window, width, height);
    }
    void region(Box box, int x, int y, int logicalWidth, int logicalHeight, auto&& draw) {
        if (box.w < 1 || box.h < 1)
            return;
        const auto pointer = mouse;
        const auto input = gestures;
        int w = width, h = height;
        width = logicalWidth;
        height = logicalHeight;
        const auto parent = clip_;
        const bool nested = local_;
        const int dx = box.x - x, dy = box.y - y;
        clip_ = absolute(box);
        if (nested) {
            const int right = std::min(clip_.x + clip_.w, parent.x + parent.w);
            const int bottom = std::min(clip_.y + clip_.h, parent.y + parent.h);
            clip_.x = std::max(clip_.x, parent.x);
            clip_.y = std::max(clip_.y, parent.y);
            clip_.w = right - clip_.x;
            clip_.h = bottom - clip_.y;
        }
        local_ = true;
        dx_ += dx;
        dy_ += dy;
        mouse.inside = hover(box);
        mouse.pressed &= mouse.inside;
        mouse.x -= dx;
        mouse.y -= dy;
        mouse.pressX -= dx;
        mouse.pressY -= dy;
        mouse.releaseX -= dx;
        mouse.releaseY -= dy;
        if (!box.contains(gestures.wheelX, gestures.wheelY)) {
            gestures.rows = gestures.columns = 0;
            gestures.wheel = gestures.horizontal = 0;
        }
        gestures.wheelX -= dx;
        gestures.wheelY -= dy;
        draw();
        local_ = nested;
        clip_ = parent;
        dx_ -= dx;
        dy_ -= dy;
        mouse = pointer;
        gestures = input;
        width = w;
        height = h;
    }
    // A studio owns its local coordinate system, including nested menus and
    // preview quads. Clip glyphs at the parent without moving their baseline.
    void viewport(Box area, Box content, auto&& draw) {
        auto clip = visible(area);
        if (clip.w <= 0 || clip.h <= 0) return;
        const int parentX = view_ ? view_->x : 0, parentY = view_ ? view_->y : 0;
        clip.x += parentX;
        clip.y += parentY;
        if (usedRoots_ == roots_.size()) {
            auto object = runtime_.createObject("Editor");
            if (!object) { failure_ = object.error(); return; }
            remember((*object)->id());
            auto rect = (*object)->addComponent<UI::RectTransform>();
            if (!rect) { failure_ = rect.error(); return; }
            roots_.push_back({(*object)->id(), *rect});
        }
        const auto [id, rect] = roots_[usedRoots_++];
        const auto bounds = pixels(clip);
        *rect = {.parent = canvas_, .x = float(bounds.x), .y = float(bounds.y),
                 .width = float(bounds.w), .height = float(bounds.h), .clipChildren = true};
        region(area, content.x, content.y, content.w, content.h, [&] {
            const View view{id, clip, parentX + dx_, parentY + dy_, bounds.x, bounds.y};
            const auto* previous = std::exchange(view_, &view);
            const int dx = std::exchange(dx_, 0), dy = std::exchange(dy_, 0);
            local_ = false;
            draw();
            local_ = true;
            dx_ = dx;
            dy_ = dy;
            view_ = previous;
        });
    }
    Status finish() {
        display_.present(runtime_.draw(), firstCommand_);
        firstCommand_ = runtime_.draw().commandCount();
        for (auto i = used_; i < elements_.size(); ++i)
            elements_[i].rect->visible = false;
        if (!failure_.empty())
            return fail(failure_);
        return {};
    }
    bool hover(Box box) const { return mouse.inside && box.contains(mouse.x, mouse.y); }
    void cursor(Box box, CursorShape shape) {
        if (hover(box)) cursor_ = shape;
    }
    CursorShape cursor() const { return cursor_; }
    Box absolute(Box box) const {
        if (local_) {
            box.x += dx_;
            box.y += dy_;
        }
        return box;
    }
    Box visible(Box box) const {
        box = absolute(box);
        auto clip = local_ ? clip_ : Box{0, 0, width, height};
        if (view_) {
            const auto& b = view_->clip;
            const int x = b.x - view_->x, y = b.y - view_->y;
            const int right = std::min(clip.x + clip.w, x + b.w), bottom = std::min(clip.y + clip.h, y + b.h);
            clip.x = std::max(clip.x, x);
            clip.y = std::max(clip.y, y);
            clip.w = right - clip.x;
            clip.h = bottom - clip.y;
        }
        const int left = std::max(box.x, clip.x), top = std::max(box.y, clip.y);
        return {left, top, std::max(0, std::min(box.x + box.w, clip.x + clip.w) - left),
                           std::max(0, std::min(box.y + box.h, clip.y + clip.h) - top)};
    }
    Box localVisible(Box area) const {
        const auto origin = absolute({});
        auto box = visible(area);
        box.x -= origin.x;
        box.y -= origin.y;
        return box;
    }
    bool click(Box box) const { return mouse.pressed && hover(box); }
    int horizontal(Box box) const { return box.contains(gestures.wheelX, gestures.wheelY) ? gestures.columns : 0; }
    int scroll(Box box) const { return box.contains(gestures.wheelX, gestures.wheelY) ? gestures.rows : 0; }
    // Positive wheel input zooms in. List rows use the opposite sign and lose fractional steps.
    float zoomSteps(Box box) const { return box.contains(gestures.wheelX, gestures.wheelY) ? gestures.wheel : 0.f; }
    void fill(Box area, unsigned value) { rawFill(area, color(value)); }
    void rawFill(Box area, unsigned color) {
        if (auto* el = take(area)) {
            el->image->color = color << 8 | 255;
            el->label->text.clear();
        }
    }
    Box group(Box area, std::string_view title, int reserve = 0) {
        const UI::Group style{.padding=6, .headerHeight=23, .titleSize=14, .background=0,
                              .borderColor=(color(Palette::border) << 8) | 255,
                              .headerColor=(color(Palette::background) << 8) | 255,
                              .titleColor=(color(Palette::heading) << 8) | 255};
        const auto frame = UI::decoration::Frame::layout({area.x, area.y, area.w, area.h}, style, !title.empty());
        frame.draw(style, [&](UI::Pixels r, unsigned color) {
            rawFill({r.x, r.y, r.width, r.height}, color >> 8);
            return true;
        });
        const auto& c = frame.caption;
        if (!c.empty()) textWithFont({c.x, c.y, c.width - reserve, c.height}, title, style.titleColor >> 8, "", style.titleSize);
        const auto& body = frame.content;
        return {body.x, body.y, body.width, body.height};
    }
    void separator(Box box, bool vertical = false, unsigned color = Palette::divider) {
        const auto r = UI::decoration::line({box.x, box.y, box.w, box.h}, {.vertical=vertical});
        fill({r.x, r.y, r.width, r.height}, color);
    }
    void outline(Box b, unsigned color) {
        fill({b.x, b.y, b.w, 1}, color);
        fill({b.x, b.y + b.h - 1, b.w, 1}, color);
        fill({b.x, b.y, 1, b.h}, color);
        fill({b.x + b.w - 1, b.y, 1, b.h}, color);
    }
  private:
    void label(Box area, std::string_view text, unsigned color, std::string_view font, float pixels,
               bool center, float cellWidth = 0) {
        if (auto* el = take(area, cellWidth > 0)) {
            el->image->color = 0;
            el->label->text = text;
            el->label->align = center ? "center" : "left";
            el->label->font = font;
            el->label->size = pixels;
            el->label->cellWidth = cellWidth;
            el->label->color = colors().resolve(color) << 8 | 255;
        }
    }
  public:
    void textWithFont(Box area, std::string_view text, unsigned color, std::string_view font, float size,
                      bool center = false) {
        label(area, text, color, font, size * display_.factor(), center);
    }
    void monoText(Box area, std::string_view text, unsigned color, int advance = MonoFont::advance,
                  bool center = false) {
        const float cell = display_.horizontal(advance);
        if (display_.percent() < 100 && cell >= 6.5f) {
            const auto strike = MonoFont::compact(cell);
            label(area, text, color, strike.font, strike.pixels, center, cell);
        } else {
            textWithFont(area, text, color, MonoFont::path, MonoFont::sizeFor(advance), center);
        }
    }
    void text(Box area, std::string_view text, unsigned color = Palette::text, bool center = false,
              bool mono = false) {
        if (mono) monoText(area, text, color, MonoFont::advance, center);
        else textWithFont(area, text, color, "", 14.f, center);
    }
    bool button(Box b, std::string_view title, bool active = false, bool enabled = true) {
        fill(b, active ? Palette::focus : Palette::border);
        if (b.w > 2 && b.h > 2)
            fill({b.x + 1, b.y + 1, b.w - 2, b.h - 2},
                 active ? Palette::accent : hover(b) && enabled ? Palette::hover : Palette::button);
        if (!title.empty()) text(b, title, enabled ? Palette::text : Palette::disabled, true);
        return enabled && click(b);
    }
};
}
