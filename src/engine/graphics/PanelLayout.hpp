#pragma once

#include <Alpha/Engine/Display2D.hpp>
#include <Alpha/Engine/WidgetStyle.hpp>
#include <algorithm>
#include <string_view>
#if !ALPHA_PS1
#include <Alpha/Engine/WidgetLayout.hpp>
#endif

namespace Alpha::Engine::UI {
#if ALPHA_PLAY_MODULE
class PanelTrace {
    static inline thread_local PanelTrace* current_{};
    PanelTrace* previous_{};
    bool isolated_;
    void* context_;
    void (*paint_)(void*, unsigned, unsigned, unsigned);
    unsigned (*emit_)(void*, std::string_view, WidgetArea, float, unsigned);

  public:
    template<class Sink>
    explicit PanelTrace(Sink& sink, bool isolated = false)
        : previous_(current_), isolated_(isolated), context_(&sink),
          paint_([](void* context, unsigned id, unsigned first, unsigned end) {
              static_cast<Sink*>(context)->paint(id, first, end);
          }),
          emit_([](void* context, std::string_view name, WidgetArea area, float scale, unsigned parent) {
              return (*static_cast<Sink*>(context))(name, area, scale, parent);
          }) { current_ = this; }
    PanelTrace(const PanelTrace&) = delete;
    ~PanelTrace() { current_ = previous_; }
    static bool isolated() { return current_ && current_->isolated_; }
    static void record(std::string_view name, WidgetArea& area, float scale, unsigned parent = 0) {
        if (current_) area.trace = current_->emit_(current_->context_, name, area, scale, parent);
    }
    static void paint(unsigned id, unsigned first, unsigned end) {
        if (current_ && id && first < end) current_->paint_(current_->context_, id, first, end);
    }
};
#endif

struct PanelNode {
    const char* name;
    WidgetArea bounds;
    unsigned color, normal, highlighted;
    const PanelNode* parent{};
    constexpr PanelNode styledWith(const WidgetStyle& style, bool label, bool button) const {
        auto node = *this;
        style.panel(node, label, button);
        return node;
    }
    constexpr PanelNode styledWith(std::string_view name, bool label, bool button) const {
        auto node = *this;
        if (auto* style = widgetStyle(name)) style->panel(node, label, button);
        return node;
    }
};

template <class Definition> class PanelLayout {
#if !ALPHA_PS1
    WidgetLayout layout_;
#endif
    float scale_{1};

  public:
    WidgetArea area{};
#if ALPHA_PS1
    static constexpr bool compact = true;
#else
    static constexpr bool compact = false;
#endif
    bool load() {
#if ALPHA_PS1
        return true;
#else
        return load(Definition::source());
#endif
    }
#if !ALPHA_PS1
    bool load(std::string_view source) {
        WidgetLayout next;
        if (!next.load(source)) return false;
        for (auto key : Definition::keys)
            if (!next.contains(key)) return false;
        layout_ = std::move(next);
        return true;
    }
#endif
    void resize(WidgetArea viewport, int referenceWidth, int referenceHeight) {
        area = viewport;
        if constexpr (!compact)
            scale_ = std::max(.01f, std::min(float(area.w) / referenceWidth, float(area.h) / referenceHeight));
    }
    int px(int n) const { return int(n * scale_ + (n < 0 ? -.5f : .5f)); }
    WidgetArea place(const PanelNode& node, const PanelNode* adjusted = nullptr, WidgetArea bounds = {}) const {
#if ALPHA_PS1
        if (&node == adjusted) return bounds;
        auto parent = node.parent ? place(*node.parent, adjusted, bounds) : area;
        auto r = node.bounds;
        return {parent.x + r.x, parent.y + r.y, r.w, r.h};
#else
        auto result = layout_.place(node.name, area, scale_, adjusted ? adjusted->name : "", bounds);
#if ALPHA_PLAY_MODULE
        if (adjusted) PanelTrace::record(adjusted->name, bounds, scale_);
        PanelTrace::record(node.name, result, scale_);
#endif
        return result;
#endif
    }
    WidgetArea row(const PanelNode& group, const PanelNode& child, WidgetArea host, int i, int count) const {
#if ALPHA_PS1
        auto r = child.bounds;
        int gap = r.y;
        return {host.x + r.x, host.y + host.h - r.h - (count - 1 - i) * (r.h + gap), host.w, r.h};
#else
        auto result = layout_[group.name].row(host, i, count, layout_[child.name].sizeDelta[1], scale_);
#if ALPHA_PLAY_MODULE
        PanelTrace::record(child.name, result, scale_, host.trace);
#endif
        return result;
#endif
    }
    unsigned color(const PanelNode& node) const {
#if ALPHA_PS1
        return node.color;
#else
        return layout_[node.name].color;
#endif
    }
    unsigned button(const PanelNode& node, bool active) const {
#if ALPHA_PS1
        return (active ? node.highlighted : node.normal) >> 8;
#else
#if ALPHA_PLAY_MODULE
        const auto& spec = layout_.buttonSpec(node.name, true);
#else
        const auto& spec = layout_[node.name];
#endif
        return (active ? spec.highlighted : spec.normal) >> 8;
#endif
    }
};
}
