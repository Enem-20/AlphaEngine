#pragma once

#include "DockGroups.hpp"
#include <Alpha/Engine/SaveFile.hpp>
#include <Alpha/Contracts/IO.hpp>

namespace Editor {
struct DockPreference {
    std::string tab{"Console"}, view{"CPU"};
    bool hottest{};

    // Only fixed editor tabs survive a restart. Tool IDs refer to open
    // documents, and must never be used to reopen a file or start a process.
    struct Placement {
        std::string id;
        DockSite site{DockSite::Bottom};
        bool selected{};
        bool operator==(const Placement&) const = default;
    };
    using Layout = std::array<Placement, 3>;
    Layout layout{};

    bool operator==(const DockPreference&) const = default;
    static bool valid(std::string_view tab) {
        return tab == "Console" || tab == "Output" || tab == "Terminal" || tab == "Profiler" || tab == "Debug" || tab == "History";
    }
    static Layout capture(const DockGroups& groups) {
        Layout result{};
        size_t n{};
        for (auto site : DockGroups::sites) {
            if (site == DockSite::Bottom) continue;
            const auto& group = groups.at(site);
            for (const auto& id : group.tabs)
                if (DockGroups::console(id) && n < result.size())
                    result[n++] = {id, site, group.selected == id};
        }
        return result;
    }

    static constexpr std::string_view panes[]{"Hierarchy", "Project", "Scene", "Inspector"};
    static DockPreference load(const std::filesystem::path& path) {
        Alpha::IO::InputFile input(path);
        char tab[32]{}, view[16]{}, format[16]{};
        bool hottest{};
        if (!(input >> tab >> view >> hottest) || !valid(tab)) return {};
        DockPreference result{tab, view, hottest};
        Layout layout{};
        unsigned count{};
        if (!(input >> format >> count) || std::string_view(format) != "panels-v1" || count > layout.size())
            return result;
        // Validate the complete extension before hiding any tab in the bottom bar.
        for (unsigned i = 0; i < count; ++i) {
            char id[16]{}, pane[16]{};
            bool selected{};
            if (!(input >> id >> pane >> selected) || !DockGroups::console(id)) return result;
            const auto it = std::ranges::find(panes, std::string_view(pane));
            if (it == std::end(panes)) return result;
            const auto site = DockSite(it - panes);
            for (unsigned j = 0; j < i; ++j)
                if (layout[j].id == id || (selected && layout[j].site == site && layout[j].selected))
                    return result;
            layout[i] = {id, site, selected};
        }
        if (input.atEnd()) result.layout = std::move(layout);
        return result;
    }
    Alpha::Engine::Status save(const std::filesystem::path& path) const {
        // Keep the first line readable by editors predating movable panes.
        std::string data = tab + " " + view + (hottest ? " 1\n" : " 0\n");
        const auto count = std::ranges::count_if(layout, [](const auto& place) { return !place.id.empty(); });
        if (count) {
            data += "panels-v1 " + std::to_string(count) + "\n";
            for (const auto& place : layout) {
                if (place.id.empty()) continue;
                if (size_t(place.site) >= std::size(panes) || !DockGroups::console(place.id))
                    return Alpha::Engine::fail("Invalid saved panel");
                data += place.id + " ";
                data += panes[size_t(place.site)];
                data += place.selected ? " 1\n" : " 0\n";
            }
        }
        return Alpha::Engine::writeDocumentFile(path, data);
    }
};
}
