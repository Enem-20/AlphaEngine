#pragma once

#include "ExtensionCall.hpp"
#include "ScrollBar.hpp"

namespace Editor {
class ExtensionPanel {
    using Registry = Authoring::EditorExtensions;
    std::string selected_;
    int first_{};
    bool open_{};
    ScrollBar scroll_;

    static const Registry* registry(const Document& document) {
        return document.catalog ? document.catalog->extensions : nullptr;
    }
    static const Authoring::EditorPanel* panel(const Registry& registry, std::string_view id) {
        for (const auto& item : registry.panels)
            if (item.id == id) return &item;
        return nullptr;
    }
    void invoke(Document& document, const Authoring::EditorCommand& command, auto&& commit) {
        ExtensionCall call(document);
        call.command(command);
        close();
        if (call.pending()) commit(call);
    }

public:
    static constexpr int width = 126;
    static bool available(const Document& document) {
        const auto* source = registry(document);
        return source && (!source->panels.empty() || !source->commands.empty());
    }
    static bool inspect(Document& document, Surface& ui, Box box, std::string_view component,
                        std::string_view field, auto&& commit) {
        const auto* source = registry(document);
        if (!source || source->inspectors.empty()) return false;
        ExtensionCall call(document);
        if (!call.inspect(*source, ui, box, component, field)) return false;
        if (call.pending()) commit(call);
        return true;
    }
    bool active() const { return open_; }
    void close() { open_ = false; }
    void open(const Document& document) {
        if (!available(document)) return;
        open_ = true;
        first_ = 0;
        scroll_ = {};
    }
    bool action(Document& document, std::string_view key, auto&& commit) {
        const auto* source = registry(document);
        if (!source) return false;
        if (key == "Extensions") {
            open(document);
            return true;
        }
        if (key.starts_with("Panel/")) {
            if (auto* item = panel(*source, key.substr(6))) {
                selected_ = item->id;
                open(document);
                return true;
            }
        } else if (key.starts_with("Command/")) {
            for (const auto& command : source->commands) {
                if (command.id != key.substr(8)) continue;
                invoke(document, command, commit);
                return true;
            }
        }
        return false;
    }
    void button(Document& document, Surface& ui, int right, bool enabled) {
        if (right >= width && ui.button({right - width, ui.height - 21, width - 3, 20},
                                        "Extensions   F1", open_, enabled))
            open(document);
    }
    void draw(Document& document, Surface& ui, Window* window, auto&& commit) {
        if (!open_) return;
        const Box box{std::max(4, (ui.width - 740) / 2), std::max(4, (ui.height - 474) / 2),
                      std::min(ui.width - 8, 740), std::min(ui.height - 8, 474)};
        if (!available(document) || box.w < 164 || box.h < 112 || (ui.mouse.pressed && !ui.hover(box)) ||
            (window && window->isKeyPressed(Key::Escape))) {
            close();
            return;
        }
        const auto& source = *registry(document);
        const bool split = box.w >= 430 && !source.panels.empty();
        auto* current = panel(source, selected_);
        if (!current && split) current = &source.panels.front();
        const bool list = split || !current;
        ui.fill(box, Palette::panel);
        ui.fill({box.x, box.y, box.w, 35}, Palette::background);
        ui.outline(box, Palette::divider);
        if (ui.button({box.x + box.w - 69, box.y + 6, 62, 23}, "Close")) {
            close();
            return;
        }
        if (list) ui.text({box.x + 12, box.y + 5, box.w - 90, 25}, "Extensions", Palette::heading);
        else if (ui.button({box.x + 8, box.y + 6, 107, 23}, "< Extensions")) {
            selected_.clear();
            return;
        }
        const int sidebar = split ? std::min(218, box.w / 3) : list ? box.w : 0;
        if (list) {
            const Box menu{box.x + 8, box.y + 42, sidebar - 16, box.h - 49};
            const int rows = std::max(1, menu.h / 28);
            const int count = int(source.panels.size() + source.commands.size()) +
                              int(!source.panels.empty()) + int(!source.commands.empty());
            first_ = std::clamp(first_ + ui.scroll(menu), 0, std::max(0, count - rows));
            scroll_.vertical(ui, menu, rows, count, first_);
            int index = -first_;
            auto row = [&] {
                const int n = index++;
                return Box{menu.x, menu.y + n * 28, menu.w - (count > rows ? ScrollBar::thickness + 2 : 0),
                           n >= 0 && n < rows ? 25 : 0};
            };
            if (!source.panels.empty()) ui.text(row(), "Panels", Palette::muted);
            for (const auto& entry : source.panels) {
                auto target = row();
                if (target.h && ui.button(target, entry.title, current == &entry)) {
                    current = &entry;
                    selected_ = entry.id;
                }
            }
            if (!source.commands.empty()) ui.text(row(), "Commands", Palette::muted);
            for (const auto& command : source.commands) {
                auto target = row();
                if (target.h && ui.button(target, command.title)) {
                    invoke(document, command, commit);
                    return;
                }
            }
        }
        if (!current || (!split && list)) return;
        if (split) ui.separator({box.x + sidebar, box.y + 35, 1, box.h - 36}, true);
        const int title = split ? sidebar + 10 : 123;
        ui.text({box.x + title, box.y + 5, box.w - title - 76, 25}, current->title, Palette::text);
        ExtensionCall call(document);
        call.panel(*current, ui, {box.x + sidebar + 10, box.y + 44, box.w - sidebar - 20, box.h - 54});
        if (call.pending()) commit(call);
    }
};
}
