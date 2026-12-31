#pragma once

#include "ConsoleDock.hpp"
#include "DockGroups.hpp"
#include "StudioTabs.hpp"

namespace Editor {

// Layout and event routing for editor panes. Documents live in their original
// hosts so dragging a tab cannot reconstruct a graph or restart a terminal.
class WorkspaceDock {
    using Site = DockSite;
    ConsoleDock& console_;
    StudioTabs& tools_;
    DockGroups groups_;
    DockDrag drag_;
    std::array<Box, std::size(DockGroups::sites)> areas_{};
    Site focus_{Site::Count};
    PointerState mouse_{};
    MouseFrame gestures_;
    Window* window_{};
    bool typing_{}, blocked_{}, cancelling_{};
    static constexpr int strip = 27;
    static constexpr std::string_view names[]{"Hierarchy", "Project", "Scene", "Inspector", "Panels"};

    static bool isConsole(std::string_view id) { return DockGroups::console(id); }
    bool detached(std::string_view id) const {
        return isConsole(id) ? console_.detached(id) : tools_.detached(id);
    }
    Box area(Site site) const { return areas_[size_t(site)]; }
    Box body(Site site) const {
        auto box = area(site);
        if (!groups_.at(site).tabs.empty()) {
            box.y += strip;
            box.h = std::max(0, box.h - strip);
        }
        return box;
    }
    void suppress(Surface& ui) const {
        ui.mouse = {};
        ui.gestures = {};
    }
    Status detach(Runtime& runtime, std::string_view id) {
        if (isConsole(id)) console_.detach(id);
        else if (auto status = tools_.detach(runtime, id); !status) return status;
        focus_ = Site::Count;
        return {};
    }
    Status move(Runtime& runtime, const DockDrag::Drop& drop) {
        const auto& id = drop.id;
        if (id.empty() || id == drop.before || drop.site == Site::Count) return {};
        if (drop.detach) return detach(runtime, id);
        auto site = drop.site;
        if (isConsole(id)) {
            if (site == Site::Workspace) site = Site::Bottom;
            console_.dock(id);
            console_.relocated(id, site != Site::Bottom);
            if (site == Site::Bottom) {
                groups_.at(site).select({});
                console_.activate(id);
            }
            tools_.workspace();
        } else if (auto s = tools_.place(id, site != Site::Workspace, drop.before); !s) return s;
        groups_.move(id, site, drop.before);
        focus_ = site == Site::Workspace || (site == Site::Bottom && isConsole(id)) ? Site::Count : site;
        return {};
    }
    Status bar(Surface& ui, Site site, Runtime& runtime, bool enabled) {
        auto& group = groups_.at(site);
        const Box pane = area(site);
        const Box header{pane.x, pane.y, pane.w, strip};
        const int n = int(group.tabs.size());
        const int home = std::clamp(pane.w / 3, 53, 96);
        const bool crowded = pane.w - home - 32 < n * 80;
        const int room = std::max(1, pane.w - home - 32 - (crowded ? 42 : 0));
        const int slots = std::clamp(room / 72, 1, n);
        if (std::exchange(group.reveal, false) && !group.selected.empty()) {
            const int index = int(std::ranges::find(group.tabs, group.selected) - group.tabs.begin());
            group.first = std::clamp(group.first, index - slots + 1, index);
        }
        const bool over = ui.hover(header);
        const bool accept = enabled && !drag_.dragging();
        const int x = header.x, y = header.y + 2, end = x + header.w;
        ui.fill(header, Palette::panel);
        auto tab = [&](Box box, std::string_view id, std::string_view label) {
            if (enabled) drag_.tab(site, id, box, label);
            if (ui.button(box, label, group.selected == id, accept)) {
                group.select(id);
                focus_ = id.empty() ? Site::Count : site;
            }
        };
        tab({x+2,y,home-2,23}, {}, names[size_t(site)]);
        if (crowded) {
            if (ui.button({x+home+2,y,19,23}, "<", false, accept && group.first > 0)) --group.first;
            if (ui.button({end-49,y,19,23}, ">", false, accept && group.first + slots < n)) ++group.first;
            if (over && accept) group.first += ui.scroll(header);
        }
        group.first = std::clamp(group.first, 0, n - slots);
        const int span = std::min(161, room / slots);
        for (int i=0; i<slots; ++i) {
            const auto& id = group.tabs[group.first+i];
            const auto label = isConsole(id) ? std::string_view(id) : tools_.title(id);
            Box box{x+home+2+(crowded ? 21 : 0)+span*i,y,span-2,23};
            tab(box, id, tools_.dirty(id) ? "* " + std::string(label) : label);
            if (detached(id)) ui.outline({box.x+box.w-12,box.y+3,9,8},Palette::heading);
        }
        const auto& id = group.selected;
        if (!id.empty() && !detached(id)) {
            const Box pop{end-27,y,24,23};
            const bool open = ui.button(pop, "", false, accept);
            ui.outline({pop.x+5,y+8,11,9},Palette::text);
            ui.fill({pop.x+9,y+5,10,8},Palette::button);
            ui.outline({pop.x+9,y+5,10,8},Palette::text);
            if (open) return detach(runtime, id);
        }
        return {};
    }
    void content(Surface& ui, Site site, Runtime& runtime, float dt, bool enabled, const TextInput& input) {
        const auto& id = groups_.at(site).selected;
        auto box = body(site);
        if (id.empty() || box.w < 20 || box.h < 20) return;
        auto* keys = enabled && focus_ == site ? window_ : nullptr;
        if (!enabled || (!ui.hover(box) && !keys)) suppress(ui);
        if (isConsole(id)) {
            ui.fill(box, Palette::background);
            ui.region(box, box.x, box.y, ui.width, ui.height, [&] {
                console_.drawRelocated(id, box, keys, input.take(keys), !enabled);
            });
            if (keys) typing_ |= console_.relocatedTyping(id);
        } else if (tools_.detached(id)) {
            ui.fill(box, Palette::background);
            if (ui.button({box.x+5,box.y+5,std::min(100,box.w-10),25}, "Dock", false, enabled))
                (void)tools_.place(id, true);
        } else {
            const bool editing = tools_.drawPanel(id, ui, box, input.take(keys), keys, dt, runtime);
            if (keys) typing_ |= editing;
        }
    }

  public:
    WorkspaceDock(ConsoleDock& console, StudioTabs& tools) : console_(console), tools_(tools) {
        console_.restoreTabs(groups_);
        console_.trackTabs([this](std::string_view id, Box box) { drag_.tab(Site::Bottom, id, box); });
    }
    Status save() { return console_.save(&groups_); }
    DockDrag& drag() { return drag_; }
    bool typing() const { return typing_; }
    bool dragging() const { return drag_.dragging(); }
    bool cancelled() const { return cancelling_; }
    bool grouped(Site site) const { return !groups_.at(site).tabs.empty(); }
    bool showing(Site site) const { return groups_.at(site).selected.empty(); }
    Box native(Site site) const { return showing(site) ? body(site) : Box{}; }
    Box coveredBottom() const { return showing(Site::Bottom) ? Box{} : area(Site::Bottom); }
    void show(Site site) {
        groups_.at(site).select({});
        if (focus_ == site) focus_ = Site::Count;
    }
    bool activate(std::string_view id) {
        auto site = groups_.owner(id);
        if (site == Site::Workspace || (site == Site::Bottom && isConsole(id))) return false;
        groups_.at(site).select(id);
        focus_ = site;
        return true;
    }

    void begin(Surface& ui, Window* keys, bool blocked) {
        groups_.prune([&](std::string_view id) { return !tools_.title(id).empty(); });
        if (auto request = tools_.takeRequest(); !request.empty()) activate(request);
        typing_ = false;
        blocked_ = blocked;
        const bool held = drag_.pressed();
        drag_.beginFrame(ui, blocked, keys);
        cancelling_ = held && !drag_.pressed();
        if (focus_ != Site::Count && (showing(focus_) || detached(groups_.at(focus_).selected))) focus_ = Site::Count;
    }
    // Save pointer input before Lua layout and keyboard shortcuts can act on
    // a click meant for a tool embedded over one of the standard panels.
    void route(Surface& ui, Window*& window) {
        mouse_ = ui.mouse;
        gestures_ = ui.gestures;
        window_ = window;
        if (dragging() || cancelling_) {
            suppress(ui);
            window = nullptr;
            return;
        }
        if (blocked_) return;
        if (window && window->isKeyPressed(Key::Grave) &&
            (window->isKeyDown(Key::LeftCtrl) || window->isKeyDown(Key::RightCtrl)) && console_.relocated("Terminal")) {
            activate("Terminal");
        }
        const bool click = mouse_.pressed || gestures_.pressed;
        if (click) focus_ = Site::Count;
        for (auto site : DockGroups::sites) {
            if (groups_.at(site).tabs.empty() || !ui.hover(area(site))) continue;
            if (!showing(site) || !ui.hover(body(site))) {
                if (click && !showing(site) && ui.hover(body(site))) focus_ = site;
                suppress(ui);
                break;
            }
        }
        if (focus_ != Site::Count) window = nullptr;
    }
    void layout(Box hierarchy, Box project, Box scene, Box inspector, Box bottom) {
        // Leave the original Lua/native tool selectors in place when Panels
        // is selected. The group header occupies the adjoining scene edge.
        if (!groups_.at(Site::Bottom).tabs.empty() && scene.h > 2*strip && bottom.w > 0 &&
            scene.x == bottom.x && std::abs(scene.y + scene.h - bottom.y) <= 10) {
            scene.h -= strip;
            bottom.y -= strip;
            bottom.h += strip;
        }
        areas_ = {hierarchy, project, scene, inspector, bottom};
        for (auto site : DockGroups::sites) drag_.target(site, area(site));
    }
    Status draw(Surface& ui, Runtime& runtime, const TextInput& input, float dt, bool modal, bool toolsBusy = false) {
        const auto saved = ui.mouse;
        auto gestures = std::move(ui.gestures);
        const bool enabled = !modal && !blocked_ && !dragging() && !cancelling_;
        Status status;
        for (auto site : DockGroups::sites) {
            if (groups_.at(site).tabs.empty() || area(site).w < 110 || area(site).h < strip) continue;
            ui.mouse = mouse_;
            ui.gestures = gestures_;
            if (!enabled) suppress(ui);
            if (auto s = bar(ui, site, runtime, enabled || dragging()); !s) {
                status = std::move(s);
                break;
            }
            const bool interactive = enabled && (!toolsBusy || isConsole(groups_.at(site).selected));
            content(ui, site, runtime, dt, interactive, input);
        }
        ui.mouse = saved;
        ui.gestures = std::move(gestures);
        return status;
    }
    Status finish(Surface& ui, Runtime& runtime) {
        if (auto drop = drag_.finish(ui)) return move(runtime, *drop);
        return {};
    }
};
}
