#pragma once
#include "IsolateView.hpp"
#include "PanelStage.hpp"
#include "StageField.hpp"

namespace Editor {
class WidgetIsolation {
    IsolateView camera_;
    unsigned root_{};
    Box viewport_{}, bar_{};
    bool ready_{};
    int interaction_{};
    std::vector<std::string> states_;
    std::vector<std::string_view> labels_;
    static int cycle(Surface& ui, int x, int y, int w, std::string_view label) {
        if (ui.button({x, y, 23, 23}, "<")) return -1;
        ui.text({x + 30, y, w - 55, 23}, label);
        return ui.button({x + w - 23, y, 23, 23}, ">") ? 1 : 0;
    }

  public:
    void begin(Surface& ui, Box region, Box view, unsigned root, PanelStage* panel, PreviewContext& context,
               bool interactive, bool testing, bool layout, StageField& field) {
        if (root_ != root) {
            camera_.reset();
            root_ = root;
            interaction_ = 0;
            ready_ = false;
            context.autoSelect = panel && root;
            context.focus = panel && root ? panel->find(root)->text : "";
            context.requested.clear();
            if (panel) panel->select(root);
        }
        if (!root) return;
        if (testing || !interactive) interaction_ = 0;
        int y = region.y + region.h - 28;
        bar_ = {region.x + 6, y, region.w - 12, 23};
        viewport_ = view;
        viewport_.h = std::max(1, std::min(view.h, y - 5 - view.y));
        ui.fill({region.x, y - 4, region.w, 32}, Palette::surface);
        int left = bar_.x + 182;
        if (panel && !layout && !context.states.empty() && bar_.w >= 332) {
            if (context.states.size() == 1 && context.active == context.states.front())
                ui.text({left, y, 146, 23}, context.active);
            else {
                if (!field.choosing() && states_ != context.states) {
                    states_ = context.states;
                    labels_.assign(states_.begin(), states_.end());
                }
                const auto current = std::ranges::find(states_, context.active) - states_.begin();
                field.selector(ui, {left, y, 146, 23}, "state", labels_, int(current), [this, &context](int next) {
                    if (!std::ranges::contains(context.states, states_[next])) return;
                    context.requested = states_[next];
                    camera_.reset();
                    ready_ = false;
                }, context.active.empty() ? std::string_view("State") : std::string_view(context.active));
            }
            left += 160;
        } else if (interactive && !testing && bar_.w >= 332) {
            static constexpr std::string_view labels[]{"Normal", "Hover", "Pressed"};
            field.selector(ui, {left, y, 146, 23}, "interaction", labels, interaction_, [this](int next) { interaction_ = next; });
            left += 160;
        }
        if (panel && !layout && panel->count() > 1 && left + 112 <= bar_.x + bar_.w) {
            auto value = std::to_string(panel->current() + 1) + " / " + std::to_string(panel->count());
            if (auto delta = cycle(ui, left, y, 112, value)) {
                panel->step(delta);
                ready_ = false;
            }
            left += 126;
        }
        if (left + 204 <= bar_.x + bar_.w) ui.text({left, y, 204, 23}, "Wheel zoom   MMB pan", Palette::muted);
    }
    int interaction() const { return interaction_; }
    void focus(Surface& ui, Box subject, bool drag) {
        camera_.update(ui, viewport_, subject, bar_, drag);
        ready_ = true;
    }
    auto pointer(const Surface& ui) const {
        auto p = ui.mouse;
        if (root_) {
            if (ready_)
                camera_.inverse(p);
            else
                p.inside = false;
            if (!p.inside) p.pressed = p.down = false;
        }
        return p;
    }
    Box screen(Box box) const { return root_ ? camera_.map(box) : box; }
    float scale() const { return root_ ? camera_.scale() : 1; }
    void draw(GameFrame& frame, unsigned start, PanelStage* panel, Box view) {
        if (panel) panel->collect(root_);
        unsigned index = start;
        frame.filterFrom(start, [&](auto& command) {
            return (!panel || panel->contains(command, view, index++)) && camera_.project(frame, command);
        });
    }
    Box viewport() const { return viewport_; }
};
}
