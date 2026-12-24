#pragma once

#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Engine/UI.hpp>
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
        unsigned panel{0x383838}, background{0x303030}, button{0x404040}, accent{0x325d89},
            textColor{0xd0d0d0};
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
        local_ = true;
        clip_ = box;
        dx_ = box.x - x;
        dy_ = box.y - y;
        mouse.inside = hover(box);
        mouse.pressed &= mouse.inside;
        mouse.x -= dx_;
        mouse.y -= dy_;
        mouse.pressX -= dx_;
        mouse.pressY -= dy_;
        mouse.releaseX -= dx_;
        mouse.releaseY -= dy_;
        if (!box.contains(gestures.wheelX, gestures.wheelY))
            gestures.rows = gestures.columns = 0;
        gestures.wheelX -= dx_;
        gestures.wheelY -= dy_;
        draw();
        local_ = false;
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
        case 0x383838:
            color = theme.panel;
            break;
        case 0x303030:
            color = theme.background;
            break;
        case 0x404040:
            color = theme.button;
            break;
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
            if (color == 0xd0d0d0 || color == 0xe0e0e0)
                color = theme.textColor;
            el->label->color = color << 8 | 255;
        }
    }
    void text(Box area, std::string_view text, unsigned color = 0xd0d0d0, bool center = false,
              bool mono = false) {
        textWithFont(area, text, color, mono ? "ui/Code.fnt" : "", mono ? 9.f * 36 / 22 : 14, center);
    }
    bool button(Box b, std::string_view title, bool active = false, bool enabled = true) {
        fill(b, active ? 0x325d89 : hover(b) && enabled ? 0x565656 : 0x404040);
        outline(b, 0x232323);
        text(b, title, enabled ? 0xe0e0e0 : 0x808080, true);
        return enabled && click(b);
    }
};
}
