#pragma once

#include <Alpha/Engine/Display2D.hpp>
#include <algorithm>
#include <string_view>
#if !ALPHA_PS1
#include <Alpha/Engine/WidgetLayout.hpp>
#endif

namespace Alpha::Engine::UI {
struct PanelNode {
    const char* name;
    WidgetArea bounds;
    unsigned color, normal, highlighted;
    const PanelNode* parent{};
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
        return layout_.place(node.name, area, scale_, adjusted ? adjusted->name : "", bounds);
#endif
    }
    WidgetArea row(const PanelNode& group, const PanelNode& child, WidgetArea host, int i, int count) const {
#if ALPHA_PS1
        auto r = child.bounds;
        int gap = r.y;
        return {host.x + r.x, host.y + host.h - r.h - (count - 1 - i) * (r.h + gap), host.w, r.h};
#else
        return layout_[group.name].row(host, i, count, layout_[child.name].sizeDelta[1], scale_);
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
        const auto& spec = layout_[node.name];
        return (active ? spec.highlighted : spec.normal) >> 8;
#endif
    }
};
}
