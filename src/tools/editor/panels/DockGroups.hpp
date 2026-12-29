#pragma once

#include "DockDrag.hpp"

namespace Editor {

// The native pane is always the first tab. An empty selection means that
// pane is visible. Only movable tabs have IDs and change owners.
class DockGroups {
  public:
    struct Group {
        std::vector<std::string> tabs;
        std::string selected;
        int first{};
        bool reveal{};

        void select(std::string_view id) {
            selected = id;
            reveal = true;
        }
        void remove(std::string_view id) {
            auto it = std::ranges::find(tabs, id);
            if (it == tabs.end()) return;
            const bool current = selected == id;
            it = tabs.erase(it);
            if (current) {
                if (tabs.empty()) select({});
                else select(it == tabs.end() ? tabs.back() : *it);
            }
        }
    };
    static constexpr DockSite sites[]{DockSite::Hierarchy, DockSite::Project, DockSite::Scene,
                                      DockSite::Inspector, DockSite::Bottom};
    static constexpr bool console(std::string_view id) {
        return id == "Console" || id == "Output" || id == "Terminal";
    }

  private:
    std::array<Group, std::size(sites)> groups_;

  public:
    Group& at(DockSite site) { return groups_[size_t(site)]; }
    const Group& at(DockSite site) const { return groups_[size_t(site)]; }
    DockSite owner(std::string_view id) const {
        for (auto site : sites)
            if (std::ranges::contains(at(site).tabs, id)) return site;
        return console(id) ? DockSite::Bottom : DockSite::Workspace;
    }
    void move(const std::string& id, DockSite site, std::string_view before = {}) {
        if (site == DockSite::Count || id.empty() || id == before) return;
        for (auto& group : groups_) group.remove(id);
        if (site == DockSite::Workspace || (site == DockSite::Bottom && console(id))) return;
        auto& group = at(site);
        group.tabs.insert(std::ranges::find(group.tabs, before), id);
        group.select(id);
    }
    void prune(auto&& live) {
        for (auto& group : groups_) {
            if (!std::erase_if(group.tabs, [&](const auto& id) { return !console(id) && !live(id); })) continue;
            if (!group.selected.empty() && !std::ranges::contains(group.tabs, group.selected))
                group.select(group.tabs.empty() ? std::string_view{} : group.tabs.front());
        }
    }
};
}
