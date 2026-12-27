#pragma once
#include "Palette.hpp"

#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Engine/UIGroup.hpp>
#include <vector>
#include "EditorMouse.hpp"

namespace Editor {
using namespace Alpha::Engine;
struct Box {
    int x, y, w, h;
    bool contains(float px, float py) const { return px >= x && px < x + w && py >= y && py < y + h; }
};

class Surface {
    struct Element {
        UI::RectTransform* rect;
        UI::Image* image;
        UI::Text* label;
    };
    Runtime& runtime_;
    EditorMouse input_;
    std::vector<Element> elements_;
    unsigned used_{};
    std::uint64_t revision_{};
    std::string failure_;
    Box clip_{};
    int dx_{}, dy_{};
    bool local_{};
    Element* take(Box area) {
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
        if (used_ == elements_.size()) {
            auto built = runtime_.createObject("Editor");
            if (!built) {
                failure_ = built.error();
                return nullptr;
            }
            auto* owner = *built;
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
        auto& rect = *node.rect;
        rect.visible = true;
        rect.x = area.x;
        rect.y = area.y;
        rect.width = area.w;
        rect.height = area.h;
        rect.order = 10000 + int(used_);
        return &node;
    }

  public:
    struct Theme {
        unsigned panel{Palette::panel}, background{Palette::background}, button{Palette::button},
            accent{Palette::accent}, textColor{Palette::text};
    } theme;
    PointerState mouse{};
    MouseFrame gestures{};
    int width{}, height{};
    explicit Surface(Runtime& runtime) : runtime_(runtime) {}
    static std::uint64_t revision(auto& game) {
        if constexpr (requires { game.sceneRevision(); })
            return game.sceneRevision().value_or(0);
        else
            return 0;
    }
    void reset() {
        elements_.clear();
        used_ = 0;
        revision_ = revision(runtime_);
    }
    void begin(Window* window) {
        if (revision_ != revision(runtime_))
            reset();
        if (!window) {
            used_ = 0;
            width = 1360;
            height = 810;
            mouse = {};
            gestures = {};
            return;
        }
        used_ = 0;
        mouse = window->pointer().value_or(PointerState{});
        width = mouse.drawableWidth > 0 ? mouse.drawableWidth : int(window->width().value_or(1280));
        height = mouse.drawableHeight > 0 ? mouse.drawableHeight : int(window->height().value_or(720));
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
        if (!box.contains(gestures.wheelX, gestures.wheelY))
            gestures.rows = gestures.columns = 0;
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
    Status finish() {
        for (auto i = used_; i < elements_.size(); ++i)
            elements_[i].rect->visible = false;
        if (!failure_.empty())
            return fail(failure_);
        return {};
    }
    bool hover(Box box) const { return mouse.inside && box.contains(mouse.x, mouse.y); }
    Box absolute(Box box) const {
        if (local_) {
            box.x += dx_;
            box.y += dy_;
        }
        return box;
    }
    bool click(Box box) const { return mouse.pressed && hover(box); }
    int horizontal(Box box) const { return box.contains(gestures.wheelX, gestures.wheelY) ? gestures.columns : 0; }
    int scroll(Box box) const { return box.contains(gestures.wheelX, gestures.wheelY) ? gestures.rows : 0; }
    void fill(Box area, unsigned color) {
        switch (color) {
        case Palette::panel:
        case 0x383838:
            color = theme.panel;
            break;
        case Palette::background:
        case 0x303030:
            color = theme.background;
            break;
        case Palette::button:
        case 0x404040:
            color = theme.button;
            break;
        case Palette::accent:
        case 0x325c87:
        case 0x325d89:
            color = theme.accent;
            break;
        }
        rawFill(area, color);
    }
    void rawFill(Box area, unsigned color) {
        if (auto* el = take(area)) {
            el->image->color = color << 8 | 255;
            el->label->text.clear();
        }
    }
    Box group(Box area, std::string_view title, int reserve = 0) {
        const UI::Group style{.padding=6, .headerHeight=23, .titleSize=14, .background=0,
                              .borderColor=(Palette::border << 8) | 255, .headerColor=(theme.background << 8) | 255,
                              .titleColor=(Palette::heading << 8) | 255};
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
        rawFill({r.x, r.y, r.width, r.height}, color);
    }
    void outline(Box b, unsigned color) {
        fill({b.x, b.y, b.w, 1}, color);
        fill({b.x, b.y + b.h - 1, b.w, 1}, color);
        fill({b.x, b.y, 1, b.h}, color);
        fill({b.x + b.w - 1, b.y, 1, b.h}, color);
    }
    void textWithFont(Box area, std::string_view text, unsigned color, std::string_view font, float size,
                      bool center = false) {
        if (auto* el = take(area)) {
            el->image->color = 0;
            el->label->text = text;
            el->label->align = center ? "center" : "left";
            el->label->font = font;
            el->label->size = size;
            if (color == Palette::text || color == 0xd0d0d0 || color == 0xe0e0e0)
                color = theme.textColor;
            el->label->color = color << 8 | 255;
        }
    }
    void text(Box area, std::string_view text, unsigned color = Palette::text, bool center = false,
              bool mono = false) {
        textWithFont(area, text, color, mono ? "ui/Code.fnt" : "", mono ? 9.f * 36 / 22 : 14, center);
    }
    bool button(Box b, std::string_view title, bool active = false, bool enabled = true) {
        rawFill(b, active ? Palette::focus : Palette::border);
        if (b.w > 2 && b.h > 2)
            rawFill({b.x + 1, b.y + 1, b.w - 2, b.h - 2},
                    active ? theme.accent : hover(b) && enabled ? Palette::hover : theme.button);
        text(b, title, enabled ? Palette::text : Palette::disabled, true);
        return enabled && click(b);
    }
};
}
