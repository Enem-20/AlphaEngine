#pragma once

#include <Alpha/Engine/PanelData.hpp>
#if ALPHA_PLAY_MODULE && !ALPHA_PS1
#include <Alpha/Engine/LivePanels.hpp>
#endif

namespace Alpha::Engine::UI {
#if ALPHA_PLAY_MODULE && !ALPHA_PS1
// A mounted layout can move with its game system. Keep its binding with the data,
// never with the address of the WidgetLayout wrapper.
class WidgetLayout {
    std::shared_ptr<LivePanels::Layout> slot_;
    const PanelData& data() const {
        static const PanelData empty;
        return slot_ ? slot_->data : empty;
    }

public:
    bool load(std::string_view text, std::string_view theme = {}) {
        auto next = std::make_shared<LivePanels::Layout>();
        next->theme = theme;
        if (!next->data.load(text, theme, &next->path) || !LivePanels::attach(next)) return false;
        slot_ = std::move(next);
        return true;
    }
    float scale(float fallback = 1) const { return data().scale(fallback); }
    bool contains(std::string_view key) const { return data().contains(key); }
    const WidgetSpec& operator[](std::string_view key) const {
        LivePanels::read(slot_, key, LivePanels::Field::Color);
        return data()[key];
    }
    const WidgetSpec& buttonSpec(std::string_view key, bool opaque = false) const {
        LivePanels::read(slot_, key, opaque ? LivePanels::Field::OpaqueButton : LivePanels::Field::Button);
        return data()[key];
    }
    void visit(WidgetArea area, float scale, auto&& draw, bool includeHidden = false) const {
        data().visit(area, scale, draw, includeHidden);
    }
    void each(auto&& visit) const { data().each(visit); }
    WidgetArea place(std::string_view key, WidgetArea host, float scale,
                     std::string_view adjusted = {}, WidgetArea bounds = {}, Pixels* clip = nullptr) const {
        return data().place(key, host, scale, adjusted, bounds, clip);
    }
};
#else
using WidgetLayout = PanelData;
#endif
}
