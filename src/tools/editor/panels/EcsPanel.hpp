#pragma once

#include "TextInput.hpp"
#include "EcsEdit.hpp"
#include "../core/Time.hpp"
#include <Alpha/Engine/Authoring/EcsDebug.hpp>
#include <map>

namespace Editor {
class EcsPanel {
    using Debug = Alpha::Engine::Authoring::EcsDebug;
    static constexpr int row = 20;
    struct Watch {
        std::string before, latest;
        std::uint64_t until{};
        bool seen{};
    };
    std::map<std::pair<std::string, std::string>, Watch> watches_;
    std::vector<Debug::Entity> entities_;
    std::vector<Debug::System> systems_;
    std::vector<Debug::Component> components_;
    std::vector<std::uint64_t> changed_;
    std::string component_;
    CodeDocument filter_;
    std::uint64_t selected_{};
    int first_{}, part_{}, field_{}, system_{}, left_{};
    bool typing_{};
    EcsEdit edit_;

    static int rows(Surface& ui, Box area, int& offset, int count) {
        const int visible = std::max(0, area.h / row);
        offset = std::clamp(offset + ui.scroll(area), 0, std::max(0, count - visible));
        if (count > visible && visible) {
            const int size = std::max(6, area.h * visible / count);
            ui.fill({area.x + area.w - 4, area.y + offset * (area.h - size) / (count - visible), 3, size}, Palette::divider);
        }
        return std::min(count, offset + visible);
    }
    bool matches(std::string_view name) const {
        auto lower = [](unsigned char c) { return std::tolower(c); };
        return std::ranges::contains_subrange(name, filter_.text, {}, lower, lower);
    }
    void select(std::uint64_t id) {
        if (selected_ == id) return;
        edit_.cancel();
        selected_ = id;
        component_.clear();
        components_.clear();
        watches_.clear();
        part_ = field_ = 0;
    }
    void filter(Surface& ui, Box toolbar) {
        const int clear = toolbar.w < 90 ? 18 : 23;
        Box input{toolbar.x, toolbar.y, std::min(360, toolbar.w - clear - 3), toolbar.h};
        if (ui.mouse.pressed && !ui.hover(input)) blur();
        const auto hint = input.w >= 154 ? "Name or component" : input.w >= 60 ? "Filter" : "...";
        typing_ = TextInput::field(ui, input, filter_, left_, typing_, hint);
        if (ui.button({input.x + input.w + 3, input.y, clear, input.h}, "x", false, !filter_.text.empty())) {
            filter_ = {};
            first_ = left_ = 0;
        }
    }
    void entities(Surface& ui, Box area, Runtime& runtime) {
        Debug::entities(runtime, entities_, [&](auto id) { return !ui.owns(id); });
        if (!filter_.text.empty()) {
            std::erase_if(entities_, [&](const auto& entity) {
                return !matches(entity.name) && !Debug::matchesComponent(runtime, entity.id,
                    [&](std::string_view name) { return matches(name); });
            });
        }
        if (area.h >= row * 2) {
            ui.text({area.x + 7, area.y, area.w - 12, row}, "Entities  " + std::to_string(entities_.size()),
                    Palette::heading);
            area.y += row;
            area.h -= row;
        }
        const auto end = rows(ui, area, first_, int(entities_.size()));
        if (entities_.empty()) {
            select(0);
            ui.text(area, "No matching entities", Palette::muted, true);
            return;
        }
        if (std::ranges::find(entities_, selected_, &Debug::Entity::id) == entities_.end())
            select(entities_[first_].id);
        for (int i = first_; i < end; ++i) {
            const auto& item = entities_[i];
            Box box{area.x + 2, area.y + (i - first_) * row, area.w - 7, row};
            if (ui.click(box)) select(item.id);
            if (selected_ == item.id || ui.hover(box))
                ui.fill(box, selected_ == item.id ? Palette::accent : Palette::hover);
            ui.text({box.x + 5, box.y, box.w - 37, row}, "#" + std::to_string(item.id) + "  " + item.name,
                    item.active ? Palette::text : Palette::disabled);
            ui.text({box.x + box.w - 32, box.y, 30, row}, item.active ? std::to_string(item.count) : "Off",
                    Palette::secondary, true);
        }
    }
    void track(Runtime& runtime, std::uint64_t now) {
        Debug::components(runtime, selected_, components_);
        changed_.assign(components_.size(), 0);
        for (int i = 0; i < int(components_.size()); ++i) {
            const auto& component = components_[i];
            for (const auto& field : component.fields) {
                auto [it, added] = watches_.try_emplace(std::pair{component.name, field.name});
                auto& watch = it->second;
                watch.seen = true;
                if (!added && field.value != watch.latest) {
                    watch.before = std::move(watch.latest);
                    watch.until = now + 1500;
                }
                watch.latest = field.value;
                changed_[i] = std::max(changed_[i], watch.until);
            }
        }
        std::erase_if(watches_, [](const auto& item) { return !item.second.seen; });
        for (auto& [_, watch] : watches_) watch.seen = false;
    }
    void details(Surface& ui, Box area, Runtime& runtime, auto& play, const PlayApi* api) {
        if (!selected_) return;
        auto* object = Debug::object(runtime, selected_);
        if (!object || ui.owns(selected_)) { select(0); return; }
        bool editable = true;
        if constexpr (requires { play.simulation(); }) {
            const auto info = play.simulation();
            editable = !info.recording && !info.replaying && !info.seeking;
        }
        if (!editable || !play.paused) edit_.cancel();
        const auto now = ticks();
        track(runtime, now);
        if (components_.empty()) return;
        const int width = std::min(250, area.w * 2 / 5);
        ui.fill({area.x, area.y, width, area.h}, Palette::surface);
        const int button = width >= 160 ? 62 : 38;
        ui.text({area.x + 7, area.y, width - button - 12, row}, width < 160 ? "Type" : "Components", Palette::heading);
        if (ui.button({area.x + width - button - 4, area.y + 1, button, row - 2},
                      object->active() ? "On" : "Off", object->active(), editable)) {
            play.paused = true;
            if constexpr (requires { play.step = false; }) play.step = false;
            object->setActive(!object->active());
        }
        Box list{area.x, area.y + row, width, area.h - row};
        if (std::ranges::find(components_, component_, &Debug::Component::name) == components_.end()) {
            auto item = std::ranges::find_if(components_, [&](const auto& value) { return matches(value.name); });
            if (item == components_.end()) item = components_.begin();
            component_ = item->name;
            part_ = std::max(0, int(item - components_.begin()) - list.h / row + 1);
            field_ = 0;
        }
        const int end = rows(ui, list, part_, int(components_.size()));
        for (int i = part_; i < end; ++i) {
            Box box{list.x + 2, list.y + (i - part_) * row, width - 7, row};
            const auto& name = components_[i].name;
            if (ui.click(box)) {
                component_ = name;
                field_ = 0;
            }
            if (name == component_ || ui.hover(box))
                ui.fill(box, name == component_ ? Palette::selection : Palette::hover);
            ui.text({box.x + 5, box.y, box.w - 6, row}, name, changed_[i] > now ? Palette::warning : Palette::text);
        }
        const auto& values = std::ranges::find(components_, component_, &Debug::Component::name)->fields;
        const auto* schema = edit_.schema(api, component_);
        area.x += width;
        area.w -= width;
        const int key = std::min(170, area.w / 3);
        ui.text({area.x + 7, area.y, key - 10, row}, "Field", Palette::heading);
        Box heading{area.x + key, area.y, area.w - key, row};
        area.y += row;
        area.h -= row;
        if (values.empty()) ui.text(area, "No reflected fields", Palette::muted, true);
        const int last = rows(ui, area, field_, int(values.size()));
        bool editing = false;
        for (int i = field_; i < last; ++i) {
            const auto& field = values[i];
            const auto& watch = watches_.at({component_, field.name});
            const int y = area.y + (i - field_) * row;
            ui.text({area.x + 7, y, key - 10, row}, field.name, Palette::secondary);
            const bool changed = watch.until > now;
            Box value{area.x + key, y, area.w - key - 7, row};
            if (editable && edit_.draw(ui, value, *object, component_, field, schema, play)) {
                editing = true;
                continue;
            }
            if (changed && int(watch.before.size() + field.value.size() + 4) * 8 < value.w)
                ui.text(value, watch.before + " -> " + field.value, Palette::warning);
            else ui.text(value, field.value, changed ? Palette::warning : Palette::text);
        }
        if (!editing) edit_.cancel();
        ui.text(heading, editable ? edit_.heading() : "Read only", edit_.invalid() ? Palette::warning : Palette::heading);
    }
    void schedule(Surface& ui, Box toolbar, Box area, auto& play) {
        play.systems(systems_);
        const auto count = std::to_string(systems_.size());
        if (toolbar.w < 105)
            ui.text(toolbar, (play.paused ? "Paused " : "Live ") + count, Palette::secondary);
        else {
            ui.text({toolbar.x, toolbar.y, 62, toolbar.h}, play.paused ? "Paused" : "Playing", Palette::secondary);
            ui.text({toolbar.x + 65, toolbar.y, toolbar.w - 65, toolbar.h},
                    toolbar.w < 160 ? count : count + (systems_.size() == 1 ? " system" : " systems"), Palette::heading);
        }
        if (systems_.empty()) {
            ui.text(area, "No scene systems", Palette::muted, true);
            return;
        }
        const bool compact = area.w < 260;
        const int phase = compact ? 8 : std::min(140, area.w / 3);
        const int button = compact ? 62 : 82;
        const int action = area.x + area.w - button - 8;
        const int name = area.x + phase;
        if (area.h >= row * 2) {
            if (!compact) ui.text({area.x + 8, area.y, phase - 9, row}, "Phase", Palette::heading);
            ui.text({name, area.y, action - name - 6, row}, "System", Palette::heading);
            ui.text({action, area.y, button, row}, "State", Palette::heading, true);
            area.y += row;
            area.h -= row;
        }
        const int end = rows(ui, area, system_, int(systems_.size()));
        for (int i = system_; i < end; ++i) {
            const auto& item = systems_[i];
            const int y = area.y + (i - system_) * row;
            if (i % 2) ui.fill({area.x, y, area.w - 6, row}, Palette::surface);
            if (!compact) ui.text({area.x + 8, y, phase - 9, row}, item.phase, Palette::secondary);
            ui.text({name, y, action - name - 6, row}, item.name, item.enabled ? Palette::text : Palette::disabled);
            const auto state = compact ? (item.enabled ? "On" : "Off") : (item.enabled ? "Enabled" : "Disabled");
            if (ui.button({action, y + 1, button, row - 2}, !item.toggleable ? "Startup" : state,
                          item.enabled && item.toggleable, item.toggleable))
                (void)play.enableSystem(item.index, !item.enabled);
        }
    }

  public:
    void reset() { *this = {}; }
    void blur() { typing_ = false; edit_.cancel(); }
    bool typing() const { return typing_ || edit_.editing(); }
    std::uint64_t selected() const { return selected_; }
    void focusEntity(std::uint64_t id) {
        if (id == selected_ && filter_.text.empty()) return;
        blur();
        filter_ = {};
        first_ = left_ = 0;
        select(id);
    }
    void events(const std::vector<TextInput::Input>& events, Window* window) {
        if (edit_.editing()) return edit_.events(events, window);
        for (const auto& event : events) {
            if (!typing_) return;
            const auto key = event.key.scancode;
            if (!event.text.empty()) TextInput::insert(filter_, event.text, true);
            else if (key == Key::Escape || key == Key::Enter || key == Key::NumpadEnter) blur();
            else (void)TextInput::edit(filter_, event.key, window, true);
            first_ = 0;
            component_.clear();
        }
    }
    void draw(Surface& ui, Box toolbar, Box area, Window*, Runtime& runtime, auto& play, bool systems,
              const PlayApi* api = nullptr) {
        ui.fill(area, Palette::panel);
        if (!play.playing()) {
            blur();
            select(0);
            ui.text(toolbar, "Stopped", Palette::muted);
            ui.text(area, area.w < 235 ? "Start Play" : systems ? "Start Play to inspect systems" :
                    "Start Play to inspect entities", Palette::muted, true);
        } else if (systems) {
            blur();
            schedule(ui, toolbar, area, play);
        } else {
            filter(ui, toolbar);
            if (area.w < 340 || area.h < row * 2) edit_.cancel();
            if (area.h < row) return;
            if (area.w < 340 || area.h < row * 2) return entities(ui, area, runtime);
            const int left = std::clamp(area.w / 3, 150, 320);
            entities(ui, {area.x, area.y, left, area.h}, runtime);
            details(ui, {area.x + left, area.y, area.w - left, area.h}, runtime, play, api);
        }
    }
};
}
