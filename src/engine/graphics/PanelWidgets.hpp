#pragma once

#include <Alpha/Engine/Display2D.hpp>
#include <Alpha/Engine/WidgetTree.hpp>
#include <optional>
#if ALPHA_PLAY_MODULE && !ALPHA_PS1
#include <Alpha/Engine/LivePanels.hpp>
#endif

#if ALPHA_HAS_STATIC_REFLECTION || ALPHA_DOCUMENT_FORMATS
namespace Alpha::Engine::UI {

class PanelWidgets {
    struct Source {
        WidgetArea area{};
        unsigned text{}, color{};
#if ALPHA_PLAY_MODULE && !ALPHA_PS1
        float size{};
#endif
        float progress{-1};
        Source() noexcept {}
    };
    mutable std::optional<WidgetTree> tree_;
#if ALPHA_PLAY_MODULE && !ALPHA_PS1
    std::shared_ptr<LivePanels::Mount> mount_;
#endif
    detail::GameBuffer<Source, GameLimits::dynamic ? 0 : GameLimits::widgets> sources_;
    Source& source(GameCanvas::Object& object) {
        return sources_[tree_->ordinal(object.id())];
    }

public:
    struct Caption {
        std::string_view text;
        unsigned color;
        float size;
    };
    bool mount(GameCanvas& canvas, std::string_view screen, auto&& build) {
#if ALPHA_PLAY_MODULE && !ALPHA_PS1
        mount_ = std::make_shared<LivePanels::Mount>(canvas);
        LivePanels::Capture capture(*mount_);
#endif
        auto& tree = tree_.emplace(canvas);
        tree.customPainter();
        if (tree.create(Canvas{}) && tree.publish(screen) && build(*this)) return true;
        tree_.reset();
#if ALPHA_PLAY_MODULE && !ALPHA_PS1
        mount_.reset();
#endif
        return false;
    }
    bool add(std::string_view name, const auto&... properties) {
        if (!tree_ || !sources_.ensure(tree_->size() + 1)) return false;
        auto id = tree_->create(RectTransform{.parent = tree_->at(0)->id(), .width=0, .height=0}, properties...);
        if (!id) return false;
        sources_[tree_->size() - 1] = Source{};
        if (tree_->name(id, name)) {
#if ALPHA_PLAY_MODULE && !ALPHA_PS1
            LivePanels::bind(mount_, id, name);
#endif
            return true;
        }
        tree_->destroy(id);
        return false;
    }
    GameCanvas::Object* find(std::string_view key) const {
        return tree_ ? tree_->widget(key) : nullptr;
    }
    bool observed() const { return tree_ && tree_->accessed(); }
    bool visible() const {
        if (!observed()) return true;
        auto* root = find({});
        auto* canvas = root ? root->getComponent<Canvas>() : nullptr;
        return canvas && canvas->visible && root->active();
    }
    void show(bool value) {
        if (auto* root = find({})) root->setActive(value);
    }
    Button* button(std::string_view key) const {
        auto* item = find(key);
        return item ? item->getComponent<Button>() : nullptr;
    }
    bool enabled(std::string_view key) const {
        if (!observed()) return true;
        auto* item = find(key);
        if (!item) return true;
        auto* rect = item->getComponent<RectTransform>();
        auto* button = item->getComponent<Button>();
        return visible() && item->active() && rect && rect->visible && (!button || button->interactable);
    }
    WidgetArea place(std::string_view key, WidgetArea area) {
        auto* item = find(key);
        if (!item) return area;
        auto* rect = item->getComponent<RectTransform>();
        if (!item->active() || !rect || !rect->visible) return {};
        auto& old = source(*item).area;
        auto update = [](float& field, int& last, int& value) {
            if (field == last) field = float(value);
            last = value;
            value = field >= -65535 && field <= 65535 ? int(field) : 0;
        };
        update(rect->x, old.x, area.x);
        update(rect->y, old.y, area.y);
        update(rect->width, old.w, area.w);
        update(rect->height, old.h, area.h);
        return area;
    }
    Caption caption(std::string_view key, std::string_view value, unsigned color, float size) {
        auto* item = find(key);
        auto* label = item ? item->getComponent<Label>() : nullptr;
        if (!label) return {value, color, size};
        auto& last = source(*item);
        auto length = std::min(value.size(), sizeof(label->text) - 1);
        while (length && length < value.size() && (value[length] & 0xc0) == 0x80) --length;
        unsigned hash = 2166136261u;
        for (unsigned char c : value.substr(0, length)) hash = (hash ^ c) * 16777619u;
        if (!hash) hash = 1;
#if ALPHA_PLAY_MODULE && !ALPHA_PS1
        if (label->size == (last.text ? last.size : Label{}.size)) label->size = size;
        if (label->color == (last.text ? last.color : Label{}.color)) label->color = color;
        last.size = size;
#else
        if (!last.text && label->size == Label{}.size) label->size = size;
        if (last.color != color && (last.text || label->color == Label{}.color)) label->color = color;
#endif
        if (last.text != hash && (last.text || !label->text[0])) {
            if (length) std::memcpy(label->text, value.data(), length);
            label->text[length] = 0;
        }
        last.text = hash;
        last.color = color;
        if (length == value.size() || value.substr(0, length) != label->text) value = label->text;
        return {value, label->color, label->size};
    }
    ProgressBar progress(std::string_view key, ProgressBar input) {
        auto* item = find(key);
        auto* bar = item ? item->getComponent<ProgressBar>() : nullptr;
        if (!bar) return input;
        auto& last = source(*item);
        if (last.progress < 0) *bar = input;
        if (last.progress != input.value) bar->value = input.value;
        if (last.color != input.fill) bar->fill = input.fill;
        last.progress = input.value;
        last.color = input.fill;
        return *bar;
    }
};

}
#endif
