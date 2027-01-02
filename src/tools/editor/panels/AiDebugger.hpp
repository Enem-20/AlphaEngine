#pragma once

#include "DebugDrawPanel.hpp"
#include "EcsPanel.hpp"
#include <Alpha/Engine/NpcComponents.hpp>
#include <cstdio>
#include <span>

namespace Editor {
// Live diagnostics read simulation fields rather than the editable component
// schema. Only IDs and scroll offsets survive a frame or a Play reload.
class AiDebugger {
    using Npc = Alpha::Engine::AI::Npc;
    using Patrol = Alpha::Engine::AI::Patrol;
    using Observation = Alpha::Engine::AI::Observation;
    using Draw = Alpha::Engine::Authoring::DebugDraw;
    using Id = std::uint64_t;
    static constexpr int line = 21;
    std::vector<Id> ids_;
    int first_{}, detail_{};
    Id selected_{};

    static std::string number(float value) {
        char text[64];
        std::snprintf(text, sizeof text, "%.2f", double(value));
        return text;
    }
    static std::string point(Vec3 p) { return number(p.x) + ", " + number(p.y) + ", " + number(p.z); }
    static constexpr std::string_view sense(Observation::Sense sense) {
        constexpr std::string_view names[]{"None", "Memory", "Sound", "Sight"};
        return sense < std::size(names) ? names[sense] : "Unknown";
    }
    void details(Surface& ui, Box area, Runtime& runtime, const auto& play, const GameObject& actor) {
        const auto* npc = actor.getComponent<Npc>();
        if (!npc) return;
        const auto* patrol = actor.getComponent<Patrol>();
        const auto route = routeFor(play, actor.id());
        const auto& focus = npc->focus;
        const auto* target = focus ? runtime.findObject(focus.id) : nullptr;
        const int count = 6 + (focus ? 2 : 0) + (route.count ? 1 : 0) + (patrol && patrol->count ? 2 : 0);
        const int capacity = std::max(1, area.h / line);
        detail_ = std::clamp(detail_ + ui.scroll(area), 0, std::max(0, count - capacity));
        const int label = std::min(126, area.w / 3);
        int i = -detail_;
        auto row = [&](std::string_view title, std::string_view value, unsigned color = Palette::text) {
            const auto index = i++;
            if (index < 0 || index >= capacity) return;
            const int y = area.y + index * line;
            if (index % 2 == 0) ui.fill({area.x, y, area.w, line}, Palette::surface);
            ui.text({area.x + 6, y, label - 8, line}, title, Palette::secondary);
            ui.text({area.x + label, y, area.w - label - 4, line}, value, color);
        };
        row("Action", action(npc->mode), npc->mode == Npc::Mode::Blocked ? Palette::warning : Palette::heading);
        row("Perception", sense(focus.sense));
        if (focus) {
            row("Target", "#" + std::to_string(focus.id) + (target ? "  " + std::string(target->name()) : "  (unloaded)"),
                target ? Palette::text : Palette::warning);
            row("Observed", point(focus.position) + "   " + number(focus.age) + " s ago");
        }
        row("Position", point(actor.transform().position));
        row("Velocity", point(npc->velocity));
        row("Sensors", "Sight " + number(npc->perception.sight) + "   Hearing " + number(npc->perception.hearing));
        row("Route", route.count ? std::to_string(route.count) + " cached waypoints" : "No cached segment");
        if (route.count) row("Next", point(route.next));
        if (patrol && patrol->count) {
            row("Patrol", patrol->next < patrol->count && patrol->next < patrol->points.size()
                ? std::to_string(patrol->next + 1) + " / " + std::to_string(patrol->count) +
                  "   " + point(patrol->points[patrol->next]) : "Waypoint unavailable");
            row("Wait left", number(patrol->waiting) + " s");
        }
    }

public:
    struct Route {
        std::size_t count{};
        Vec3 next{};
    };
    static constexpr std::string_view action(Npc::Mode mode) {
        constexpr std::string_view names[]{"Idle", "Patrol", "Waiting", "Pursuit", "Investigate", "Blocked",
                                           "Planning", "Traversing"};
        static_assert(std::size(names) == unsigned(Npc::Mode::Traversing) + 1);
        return unsigned(mode) < std::size(names) ? names[unsigned(mode)] : "Unknown";
    }
    static Route routeFor(const auto& play, Id id) {
        Route result;
        if constexpr (requires { play.npcRoutes([](auto, auto) {}); })
            play.npcRoutes([&](Id actor, std::span<const Vec3> path) {
                if (actor == id && !path.empty()) result = {path.size(), path.front()};
            });
        return result;
    }

    // A nonzero return value opens the selected target in the ECS debugger.
    Id draw(Surface& ui, Box toolbar, Box area, Runtime& runtime, const auto& play,
            EcsPanel& ecs, DebugDrawPanel& geometry) {
        if (!play.playing()) {
            ui.text(area, "Start Play to inspect NPCs", Palette::muted, true);
            return 0;
        }
        ids_.clear();
        if (runtime.mayHaveComponent<Npc>())
            runtime.each<GameObject>([&](const GameObject& item) {
                if (!ui.owns(item.id()) && item.getComponent<Npc>()) ids_.push_back(item.id());
            });
        if (ids_.empty()) {
            if (selected_ && selected_ == ecs.selected()) ecs.focusEntity(0);
            selected_ = 0;
            ui.text(area, "No NPC components in this scene", Palette::muted, true);
            return 0;
        }
        if (area.h < line) return 0;
        if (ui.button({toolbar.x, toolbar.y, 64, toolbar.h}, "Paths", geometry.enabled(Draw::Paths)))
            geometry.toggle(Draw::Paths);
        const auto width = area.w < 335 ? area.w : std::clamp(area.w / 3, 124, 275);
        const Box list{area.x, area.y, width, area.h};
        auto id = std::ranges::contains(ids_, ecs.selected()) ? ecs.selected() : ids_.front();
        const int visible = std::max(1, area.h / line);
        if (id != selected_) first_ = int(std::ranges::find(ids_, id) - ids_.begin());
        first_ = std::clamp(first_ + ui.scroll(list), 0, std::max(0, int(ids_.size()) - visible));
        for (int i = first_; i < std::min(int(ids_.size()), first_ + visible); ++i) {
            const auto* item = runtime.findObject(ids_[i]);
            if (!item) continue;
            Box row{list.x, list.y + (i - first_) * line, list.w - 2, line};
            if (ui.click(row)) id = ids_[i];
            if (id == ids_[i] || ui.hover(row)) ui.fill(row, id == ids_[i] ? Palette::accent : Palette::hover);
            ui.text({row.x + 6, row.y, row.w - 9, line}, "#" + std::to_string(ids_[i]) + "  " + item->name(),
                    item->active() ? Palette::text : Palette::disabled);
        }
        if (id != selected_) detail_ = 0;
        selected_ = id;
        ecs.focusEntity(id);
        auto* actor = runtime.findObject(id);
        const auto* npc = actor ? actor->getComponent<Npc>() : nullptr;
        if (!npc) return 0;
        if (toolbar.w >= 146 && ui.button({toolbar.x + 68, toolbar.y, 78, toolbar.h}, "Target", false,
                                         npc->focus && runtime.findObject(npc->focus.id))) return npc->focus.id;
        if (toolbar.w >= 230)
            ui.text({toolbar.x + 154, toolbar.y, toolbar.w - 154, toolbar.h},
                    std::to_string(ids_.size()) + " NPCs", Palette::secondary);
        if (area.w > width) details(ui, {area.x + width, area.y, area.w - width, area.h}, runtime, play, *actor);
        return 0;
    }
};
}
