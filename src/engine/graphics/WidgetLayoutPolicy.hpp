#pragma once

#include <Alpha/Engine/WidgetSchema.hpp>

#if ALPHA_HAS_STATIC_REFLECTION || ALPHA_DOCUMENT_FORMATS
namespace Alpha::Engine::UI {

struct WidgetDefaults {
    static void prepareRow(unsigned root, GameCanvas::Object& child, RectTransform& rect) {
        if (!root || rect.parent != root) return;
        GameCanvas::eachType([&]<class T> {
            if constexpr (requires(T& item) { WidgetPolicy<T>::prepare(item, rect); })
                if (auto* item = child.getComponent<T>()) WidgetPolicy<T>::prepare(*item, rect);
        });
    }
};

struct ColumnWidgets {
    using Style = WidgetSchema::ColumnStyle;

    static bool layout(auto& tree, unsigned root, const PanelStyle& style) {
        GameCanvas::Object* object = tree.find(root);
        if (!object || !style.valid()) return false;
        auto* canvas = object->getComponent<Canvas>();
        if (!canvas || (canvas->referenceWidth > 0) != (canvas->referenceHeight > 0)) return false;
        ColumnLayout flow(style);
        for (unsigned i = 0; i < tree.size(); ++i) {
            GameCanvas::Object* child = tree.at(i);
            if (!child) return false;
            auto* rect = child->getComponent<RectTransform>();
            if (!rect || rect->parent != root) continue;
            auto h = rect->height;
            if (h == 0) {
                if (auto* label = child->getComponent<Label>()) {
                    unsigned lines = 1;
                    for (const char c : label->text) {
                        if (!c) break;
                        if (c == '\n') ++lines;
                    }
                    h = label->size * 1.4f * lines;
                }
            }
            if (!(h > 0)) return false;
            auto placed = flow.row(root, h);
            placed.visible = rect->visible;
            placed.clipChildren = rect->clipChildren;
            placed.order = rect->order;
            *rect = placed;
        }
        auto bounds = flow.root();
        return __builtin_isfinite(bounds.height) && object->addComponent(bounds) &&
               object->addComponent(Icon{.color=style.background});
    }

};

struct WidgetLayoutPolicy {
    ColumnWidgets::Style* column{};
    unsigned root{};
    struct Saved {
        unsigned id{};
        float padding{}, gap{};

#if !ALPHA_PS1
        bool describe(GameCanvas::Object& object, auto&& emit) const {
            auto* rect = object.getComponent<RectTransform>();
            auto* background = object.getComponent<Icon>();
            auto* canvas = object.getComponent<Canvas>();
            if (!rect || !background || !canvas || background->texture[0] || rect->anchorX != rect->pivotX ||
                rect->anchorY != rect->pivotY || rect->relativeWidth || rect->relativeHeight) return false;
            ColumnWidgets::Style style{.x=rect->x, .y=rect->y, .width=rect->width, .padding=padding,
                                       .gap=gap, .background=background->color};
            for (unsigned i = 0; i < 9; ++i) {
                if (rect->anchorX != float(i%3)*.5f || rect->anchorY != float(i/3)*.5f) continue;
                const auto anchor = PanelStyle::names[i];
                std::memcpy(style.anchor, anchor.data(), anchor.size()+1);
                return emit("Column", style, *canvas);
            }
            return false;
        }
#endif
    } saved;

    void reflow(auto& tree) {
        if (!saved.id) return;
        GameCanvas::Object* rootObject = tree.find(saved.id);
        if (!rootObject) {
            saved = {};
            return;
        }
        auto* bounds = rootObject->getComponent<RectTransform>();
        if (!bounds) return;
        PanelStyle style{.padding=saved.padding, .gap=saved.gap};
        ColumnLayout flow(style);
        for (unsigned i = 0; i < tree.size(); ++i) {
            GameCanvas::Object* child = tree.at(i);
            auto* rect = child->getComponent<RectTransform>();
            if (rect && rect->parent == saved.id) rect->y = flow.row(saved.id, rect->height).y;
        }
        bounds->height = flow.root().height;
    }
    bool finish(auto& tree, const ColumnWidgets::Style& settings) {
        if (!root) return true;
        PanelStyle style{.x=settings.x, .y=settings.y, .width=settings.width, .padding=settings.padding,
                         .gap=settings.gap, .background=settings.background};
        if (!style.setAnchor(settings.anchor) || !ColumnWidgets::layout(tree, root, style)) return false;
        saved = {root, settings.padding, settings.gap};
        return true;
    }

    bool canStart(unsigned count) const {
        return column && !root && count == 1;
    }
};
}
#endif
