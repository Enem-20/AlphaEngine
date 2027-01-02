#pragma once

#include "AssetPaths.hpp"
#include <Alpha/Engine/LuaUI.hpp>
#include <Alpha/Engine/JsonUI.hpp>
#include <algorithm>
#include <memory>
#include <vector>

namespace Alpha::Engine::Authoring {
#if ALPHA_PORTABLE_LUA && ALPHA_HAS_STATIC_REFLECTION
class CanvasPreview {
  public:
#if ALPHA_EDITOR
    std::map<std::string, UI::WidgetStyle, std::less<>> paletteNames;
    std::vector<UI::WidgetStyle> palettes;
    void setPalettes(std::map<std::string, UI::WidgetStyle, std::less<>> colors) {
        paletteNames = std::move(colors);
        palettes.clear();
        for (auto& [key, value] : paletteNames) {
            value.name = key;
            palettes.push_back(value);
        }
    }
#endif
    struct Widget {
        unsigned id, parent, source;
        UI::Pixels area, visible;
        size_t first;
        std::string components, text;
        bool interactive{}, canvas{};
    };
    struct Pointer {
        int x{}, y{};
        bool pressed{}, down{}, released{};
    };

  private:
    struct Screen {
        std::unique_ptr<UI::LuaScreen> lua;
        std::unique_ptr<UI::JsonScreen> json;
        bool owns(unsigned id) const { return lua ? lua->owns(id) : json->owns(id); }
    };
    struct Quad {
        UI::Pixels box;
        unsigned rgb;
        const UI::Brush* material{};
        UI::Pixels area{};
        unsigned alpha{};
        const char* texture{};
    };
    struct Capture {
        std::vector<Quad>& quads;
        CanvasPreview& preview;
        void clippedWidget(unsigned id, UI::Pixels area) { beginWidget(id, area, {}); }
        void beginWidget(unsigned id, UI::Pixels area, UI::Pixels clip) {
            auto* obj = preview.canvas.findObject(id);
            auto* rect = obj->getComponent<UI::RectTransform>();
            auto* button = obj->getComponent<UI::Button>();
            auto* slider = obj->getComponent<UI::Slider>();
            unsigned source = 0;
            while (source < preview.screens.size() && !preview.screens[source].owns(id)) ++source;
            Widget item{
                id, rect ? unsigned(rect->parent) : 0, source, area, area.intersect(clip), quads.size(), {}, {}};
            UI::GameCanvas::eachType([&]<class T> {
                if (obj->getComponent<T>()) {
                    if (!item.components.empty()) item.components += " / ";
                    item.components += UI::WidgetSchema::name<T>();
                }
            });
            if (auto* label = obj->getComponent<UI::Label>()) item.text = label->text;
            if (auto* group = obj->getComponent<UI::Group>()) item.text = group->title;
            item.canvas = obj->getComponent<UI::Canvas>() != nullptr;
            item.interactive = (button && button->interactable) || (slider && slider->interactable);
            preview.items_.push_back(std::move(item));
        }
        bool operator()(int x, int y, int w, int h, unsigned rgb) {
            quads.push_back({{x, y, w, h}, rgb});
            return true;
        }
        bool paint(const UI::Brush& brush, UI::Pixels area, UI::Pixels crop, unsigned rgba) {
            if (!materialPath(brush.material)) return false;
            quads.push_back({{crop.x, crop.y, crop.width, crop.height}, rgba >> 8, &brush, area, rgba & 255});
            return true;
        }
    };
    UI::GameCanvas canvas;
    std::vector<Screen> screens;
    std::vector<Widget> items_;
    unsigned held_{}, clicked_{};
    std::vector<Quad> quads;
    int width{}, height{};
    Status layout(const auto& view, UI::Navigation keys = {}) {
        if (width == view.w && height == view.h) return {};
        items_.clear();
        quads.clear();
        auto image = [&](const char* path, UI::Pixels area, UI::Pixels crop, unsigned rgb) {
            std::string_view key(path);
            if (key.empty() || key.starts_with('/') || key.contains("..") ||
                key.contains('\\') || key.contains(':'))
                return false;
            quads.push_back({crop, rgb, nullptr, area, 255, path});
            return true;
        };
        auto result = canvas.frame(view.w, view.h, keys, Capture{quads, *this}, image);
        if (result) {
            width = view.w;
            height = view.h;
        }
        return result;
    }

  public:
    int ordinal(unsigned id) const {
        for (auto& screen : screens) {
            int index = screen.lua ? screen.lua->ordinal(id) : screen.json->ordinal(id);
            if (index >= 0) return index;
        }
        return -1;
    }
    const auto& items() const { return items_; }
    const Widget* find(unsigned id) const {
        auto it = std::ranges::find(items_, id, &Widget::id);
        return it == items_.end() ? nullptr : &*it;
    }
    bool within(unsigned id, unsigned root) const {
        if (!root) return true;
        while (id && id != root) {
            auto* obj = canvas.findObject(id);
            auto* rect = obj ? obj->getComponent<UI::RectTransform>() : nullptr;
            id = rect ? unsigned(rect->parent) : 0;
        }
        return id == root;
    }
    const Widget* hit(int x, int y, unsigned root = 0, bool controls = false) const {
        for (auto it = items_.rbegin(); it != items_.rend(); ++it) {
            auto r = it->visible;
            if ((!controls || it->interactive) && (!it->canvas || it->id == root) && x >= r.x && y >= r.y &&
                x < r.x + r.width && y < r.y + r.height && within(it->id, root))
                return &*it;
        }
        return nullptr;
    }
    unsigned clicked() const { return clicked_; }
    Status test(const auto& view, Pointer pointer, float dt, unsigned root = 0) {
        if (auto status = layout(view); !status) return status;
        auto* over = hit(pointer.x, pointer.y, root, true);
        const auto target = over ? over->id : 0;
        if (pointer.pressed) held_ = target;
        const auto focused = held_ ? held_ : target;
        clicked_ = pointer.released && held_ == target ? target : 0;
        if (auto* widget = find(held_); widget && (pointer.down || pointer.released)) {
            auto* slider = canvas.findObject(held_)->getComponent<UI::Slider>();
            if (slider && slider->interactable)
                slider->value = std::clamp(float(pointer.x - widget->area.x) / widget->area.width, 0.f, 1.f);
        }
        if (pointer.released || !pointer.down) held_ = 0;
        canvas.requestFocus(focused);
        width = height = 0;
        if (auto status = layout(view, {.activate = clicked_ != 0, .held = held_ != 0 && held_ == target});
            !status)
            return status;
        if (auto* object = target ? canvas.findObject(target) : nullptr)
            if (auto* button = object->getComponent<UI::Button>()) button->hovered = true;
        for (auto& screen : screens) {
            auto status = screen.lua ? screen.lua->update(dt) : screen.json->update(dt);
            if (!status) return status;
        }
        width = height = 0;
        return layout(view, {.held = held_ != 0 && held_ == target});
    }
    bool empty() const { return quads.empty(); }
    Status open(const auto& code, const std::string& material) {
        width = height = 0;
        auto& screen = screens.emplace_back().lua;
        screen = std::make_unique<UI::LuaScreen>(canvas);
#if ALPHA_EDITOR
        screen->palettes(palettes);
#endif
        if (auto result = screen->setMaterial(material.c_str()); !result) return result;
        return screen->open(code.data(), unsigned(code.size()));
    }
    Status openJson(std::string_view code, const std::string& material = {}) {
        width = height = 0;
        auto& screen = screens.emplace_back().json;
        screen = std::make_unique<UI::JsonScreen>(canvas);
#if ALPHA_EDITOR
        screen->palettes(palettes);
#endif
        if (auto status = screen->setMaterial(material.c_str()); !status) return status;
        return screen->open(code);
    }
    Status prepare(const auto& view) { return layout(view); }
    Status draw(GameFrame& frame, const auto& view, auto&& available, unsigned root = 0) {
        if (auto status = layout(view); !status) {
            return status;
        }
        UI::PanelPainter painter{frame, view.x, view.y};
        size_t index = 0;
        bool visible = true;
        for (const auto& quad : quads) {
            if (root) {
                while (index < items_.size() && items_[index].first <= size_t(&quad - quads.data()))
                    visible = within(items_[index++].id, root);
                if (!visible) continue;
            }
            auto [x, y, w, h] = quad.box;
            if (quad.texture && available(quad.texture)) {
                Material image;
                image.texture = quad.texture;
                image.blend = "alpha";
                image.offsetU = float(x - quad.area.x) / quad.area.width;
                image.offsetV = float(y - quad.area.y) / quad.area.height;
                image.scaleU = float(w) / quad.area.width;
                image.scaleV = float(h) / quad.area.height;
                if (!frame.fill(view.x + x, view.y + y, w, h, quad.rgb,
                                {.material = frame.style(std::move(image))}))
                    return fail("Image exceeds UI preview draw budget");
                continue;
            }
            bool ok = quad.material && available(quad.material->material)
                          ? painter.paint(*quad.material, quad.area, {x, y, w, h}, quad.rgb << 8 | quad.alpha)
                          : painter(x, y, w, h, quad.rgb);
            if (!ok) {
                return fail("UI preview exceeds the draw budget");
            }
        }
        return {};
    }
};
#endif
}
