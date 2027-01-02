#pragma once

#include "DropdownList.hpp"
#include "Project.hpp"
#include "TextInput.hpp"
#include <algorithm>
#include <charconv>
#include <cctype>
#include <cstdio>
#include <memory>
#include <span>
#include <utility>

namespace Editor {
// A field stores a scene ID. Row indices only live in the open picker and
// ComponentInspector invalidates it on selection, scene or revision changes.
class ObjectReferencePicker {
    struct Drag {
        int id{}, owner{}, page{}, x{}, y{};
        std::uint64_t revision{};
        bool field{}, moving{};
    } drag_;
    // An empty type means the user dragged an object. Keep the source type
    // through the release frame, even if the destination row is drawn first.
    std::string draggedType_;
    int clicked_{};

    struct Search {
        CodeDocument query;
        std::string type, hint;
        int left{};
        DropdownList list;
        std::vector<int> matches;

        void filter(Document& doc, int hidden, double current) {
            matches.clear();
            const auto& scene = doc.edit.scene();
            const auto& text = query.text;
            if (text.empty()) matches.push_back(-1);
            int id{}, selected{};
            if (!text.empty()) {
                auto end = text.data() + text.size();
                const auto parsed = std::from_chars(text.data() + (text.front() == '#'), end, id);
                if (parsed.ptr != end || parsed.ec != std::errc{}) id = 0;
                if (id > 0 && text.front() == '#') {
                    const int index = doc.objectIndex(id);
                    if (index >= 0 && id != hidden && accepts(scene.objects[index], type)) matches.push_back(index);
                    list.open(0);
                    return;
                }
            }
            for (int i = 0; i < int(scene.objects.size()); ++i) {
                const auto& o = scene.objects[i];
                if (o.id == hidden || !accepts(o, type)) continue;
                if (!text.empty() && id != o.id && std::search(o.name.begin(), o.name.end(), text.begin(), text.end(),
                        [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); }) == o.name.end())
                    continue;
                if (o.id == current && text.empty()) selected = int(matches.size());
                matches.push_back(i);
            }
            list.open(selected);
        }
    };
    std::unique_ptr<Search> search_;
    Box anchor_{};
    int assigned_{-1}, hidden_{-1};
    double current_{};
    std::string caption_;

public:
    bool active() const { return search_ || assigned_ >= 0; }
    void cancelDrag() { drag_ = {}; draggedType_.clear(); clicked_ = 0; }
    void close() { search_.reset(); assigned_ = -1; cancelDrag(); }
    static bool accepts(const Object& object, std::string_view type) {
        if (type.empty() || type == "Transform" || object.builtIn(type)) return true;
        if (type == "Unregistered") return false;
        if (type == "Camera3D") return object.hasCamera();
        if (type == "Material") return !object.material.empty();
        return std::ranges::any_of(object.components, [&](const auto& c) { return c.type == type; });
    }
    static std::string_view label(Document& doc, double value, int hidden, char (&buffer)[48],
                                  std::string_view type = {}) {
        if (!value) return "None";
        int id{};
        if (Alpha::Engine::Levels::assign(id, value) && id != hidden) {
            const auto index = doc.objectIndex(id);
            if (index >= 0) {
                const auto& object = doc.edit.scene().objects[index];
                if (accepts(object, type)) return object.name;
            }
        }
        std::snprintf(buffer, sizeof(buffer), "Missing #%.0f", value);
        return buffer;
    }

    void source(Surface& ui, Document& doc, Box box, int id, std::string_view type, bool field = false) {
        if (active() || !ui.hover(box)) return;
        ui.cursor(box, CursorShape::Hand);
        if (!ui.mouse.pressed || !ui.mouse.down) return;
        const auto point = ui.absolute({int(ui.mouse.x), int(ui.mouse.y), 0, 0});
        draggedType_ = type;
        drag_ = {id, doc.edit.object()->id, doc.edit.page, point.x, point.y, doc.revision(), field};
    }
    // Read the drag once before drawing rows. A drop can target an earlier row.
    int drag(Surface& ui, Document& doc) {
        clicked_ = 0;
        if (!drag_.id) return 0;
        if ((!ui.mouse.down && !ui.mouse.released) || doc.revision() != drag_.revision || doc.edit.page != drag_.page ||
            !doc.edit.object() || doc.edit.object()->id != drag_.owner) {
            cancelDrag();
            return 0;
        }
        const auto point = ui.absolute({int(ui.mouse.x), int(ui.mouse.y), 0, 0});
        drag_.moving |= std::abs(point.x - drag_.x) > 4 || std::abs(point.y - drag_.y) > 4;
        const int id = drag_.moving ? drag_.id : 0;
        if (ui.mouse.released) {
            if (!drag_.moving && drag_.field) clicked_ = drag_.id;
            drag_ = {};
        }
        return id;
    }

    bool field(Surface& ui, Document& doc, Box row, std::string_view key, double value,
               bool enabled, bool expanded, int dragged, int hidden, std::string_view type = {}) {
        const int caption = std::min(row.w / 2, std::max(73, int(key.size()) * 8 + 6));
        const Box box{row.x + caption, row.y, row.w - caption - 26, row.h};
        const Box clear{row.x + row.w - 24, row.y, 24, row.h};
        const bool over = enabled && dragged > 0 && ui.hover(box);
        const int index = over && dragged != hidden ? doc.objectIndex(dragged) : -1;
        const bool dropping = index >= 0 && (draggedType_.empty() || type.empty() || draggedType_ == type) &&
                              accepts(doc.edit.scene().objects[index], type);
        const bool rejected = over && !dropping;
        char missing[48];
        const auto name = label(doc, dropping ? dragged : value, hidden, missing, type);
        const bool unresolved = name.data() == missing;
        if (!type.empty()) {
            if (rejected) caption_.assign("Needs ").append(type);
            else caption_.assign(name).append(" (").append(type).append(")");
        }
        ui.text({row.x, row.y, caption - 3, row.h}, key, Palette::secondary);
        ui.fill(box, dropping ? Palette::selection : enabled && ui.hover(box) ? Palette::button : Palette::field);
        ui.outline(box, rejected ? Palette::error : dropping || expanded ? Palette::focus : Palette::border);
        ui.text({box.x + 5, box.y, box.w - 23, box.h}, type.empty() ? name : std::string_view(caption_),
                rejected || unresolved ? Palette::warning : enabled ? Palette::text : Palette::disabled);
        ui.text({box.x + box.w - 19, box.y, 18, box.h}, "...", Palette::secondary, true);
        const bool erase = ui.button(clear, "x", false, enabled && value != 0);
        if (!enabled || (active() && !expanded)) return false;
        if (expanded) {
            anchor_ = ui.absolute(box);
            return true;
        }
        if (dropping && ui.mouse.released) assigned_ = dragged;
        else if (erase) assigned_ = 0;
        else if (!dragged && !unresolved && value > 0 && ui.mouse.down &&
                 ui.hover({box.x, box.y, box.w - 22, box.h})) {
            source(ui, doc, box, int(value), type, true);
        } else if (ui.click(box) || (clicked_ && clicked_ == value && ui.hover(box))) {
            search_ = std::make_unique<Search>();
            search_->type = type;
            search_->hint = type.empty() ? "Find object by name or ID" : "Find " + search_->type + " by name or ID";
            anchor_ = ui.absolute(box);
            hidden_ = hidden;
            current_ = value;
            search_->filter(doc, hidden_, current_);
        }
        return active();
    }

    // Return -1 for no change, 0 for None, or the selected scene object's ID.
    int draw(Surface& ui, Document& doc, Window* window, std::span<const TextInput::Input> events) {
        if (assigned_ >= 0) return std::exchange(assigned_, -1);
        if (!search_) return -1;
        const auto& scene = doc.edit.scene();
        using Key = Alpha::Engine::Key;
        constexpr int row = 24, header = 34, margin = 4;
        const auto area = ui.localVisible({0, 0, ui.width, ui.height});
        const int above = anchor_.y - area.y - margin;
        const int below = area.y + area.h - margin - anchor_.y - anchor_.h;
        const int capacity = std::min(10, (std::max(above, below) - header - margin) / row);
        const auto visible = ui.localVisible(anchor_);
        if (capacity < 1 || area.w < 100 || !visible.w || !visible.h) {
            close();
            return -1;
        }
        auto& state = *search_;
        auto& list = state.list;
        bool accept = false;
        for (const auto& event : events) {
            const auto key = event.key.scancode;
            if (key == Key::Escape) {
                close();
                return -1;
            }
            if (key == Key::Enter || key == Key::NumpadEnter) {
                accept = true;
                break;
            }
            if (key == Key::Up || key == Key::Down || key == Key::PageUp || key == Key::PageDown) {
                list.navigate(key, capacity, int(state.matches.size()));
                continue;
            }
            const auto before = state.query.history().head();
            if (!event.text.empty()) TextInput::insert(state.query, event.text, true);
            else if (!TextInput::edit(state.query, event.key, window, true)) continue;
            if (before != state.query.history().head()) state.filter(doc, hidden_, current_);
        }
        const int count = int(state.matches.size());
        const int rows = std::clamp(count, 1, capacity);
        const int width = std::min(std::max(290, anchor_.w), area.w - 2 * margin);
        const int height = header + row * rows + margin;
        const Box box{std::clamp(anchor_.x, area.x + margin, area.x + area.w - margin - width),
                      below >= height ? anchor_.y + anchor_.h : anchor_.y - height, width, height};
        if (ui.mouse.pressed && !ui.hover(box) && !list.dragging()) {
            close();
            return -1;
        }
        ui.fill(box, Palette::surface);
        ui.outline(box, Palette::divider);
        TextInput::field(ui, {box.x + 5, box.y + 5, width - 10, 24}, state.query, state.left, true, state.hint);
        const Box areaRows{box.x + 4, box.y + header, width - 8, rows * row};
        if (!count) {
            ui.text(areaRows, "No matching objects", Palette::muted, true);
            return -1;
        }
        const auto body = list.draw(ui, areaRows, rows, count);
        for (int i = list.first(); i < list.first() + rows; ++i) {
            const Box item{body.x, body.y + (i - list.first()) * row, body.w, row};
            const auto index = state.matches[i];
            const auto* object = index < 0 ? nullptr : &scene.objects[index];
            const int id = object ? object->id : 0;
            if (i == list.highlighted()) ui.fill(item, Palette::accent);
            if (id == current_) ui.text({item.x + 3, item.y, 16, row}, "•", Palette::heading, true);
            const int reserve = object ? std::min(101, item.w / 2) : 0;
            ui.text({item.x + 20, item.y, item.w - reserve - 20, row}, object ? std::string_view(object->name) : "None");
            if (object) ui.text({item.x + item.w - reserve, item.y, reserve, row}, "#" + std::to_string(id), Palette::secondary);
            if (ui.click(item) || (accept && list.highlighted() == i)) {
                close();
                return id;
            }
        }
        return -1;
    }
};
} // namespace Editor
