#pragma once

#include <Alpha/Engine/WidgetCanvas.hpp>
#include <Alpha/Engine/Dialogue.hpp>
#include <Alpha/Engine/DialogueInput.hpp>
#include <Alpha/Engine/PanelWidgets.hpp>

namespace Alpha::Engine::UI {
struct DialogueView {
    using Region = WidgetArea;
    struct Roles {
        std::string panel{"DialoguePanel"}, name{"Name"}, words{"DialogueText"}, next{"NextButton"},
            replies{"DialogueOptionsPanel"}, item{"DialogueOptionButton"}, caption{"DialogueOptionButtonText"};
    } roles;
    float referenceWidth{1280}, referenceHeight{800};
    using WidgetSpec = Alpha::Engine::UI::WidgetSpec;
    Alpha::Engine::UI::WidgetLayout layout;
    Region panel, next, name, words, replies;
    std::vector<Region> options;
    float scale{}, mouseX{-1}, mouseY{-1};
    int pressed{-2}, hover{-2};
    std::vector<float> highlights;
    bool keyboardFocus{};

    struct OptionKeys { std::string item, caption; };
    std::vector<OptionKeys> keys;
    PanelWidgets widgets;

    bool mount(GameCanvas& canvas, std::string_view screen, const Dialogue& story) {
        keys.clear();
        const auto count = story.maxChoices();
#if !ALPHA_PLAY_MODULE || ALPHA_PS1
        const auto& item = layout[roles.item];
#endif
        return widgets.mount(canvas, screen, [&](PanelWidgets& ui) {
            if (!ui.add(roles.panel, Group{.background=layout[roles.panel].color}) ||
                !ui.add(roles.name, Label{}) || !ui.add(roles.words, Label{}) ||
                !ui.add(roles.next, Button{.normal=layout[roles.next].color}) ||
                !ui.add(roles.replies, Group{})) return false;
            for (size_t i = 0; i < count; ++i) {
                auto suffix = i ? std::to_string(i + 1) : std::string{};
                auto& key = keys.emplace_back(roles.item + suffix, roles.caption + suffix);
#if ALPHA_PLAY_MODULE && !ALPHA_PS1
                const auto& item = layout.buttonSpec(roles.item);
#endif
                if (!ui.add(key.item, Button{.normal=item.normal, .highlight=item.highlighted,
                                             .active=item.pressed, .disabled=item.disabled}) ||
                    !ui.add(key.caption, Label{})) return false;
            }
            return true;
        });
    }
    bool enabled(size_t i) const {
        return i >= keys.size() || widgets.enabled(keys[i].item);
    }
    void resetFocus() {
        pressed = hover = -2;
        keyboardFocus = false;
        highlights.clear();
    }

    bool load(std::string_view data) {
        Alpha::Engine::UI::WidgetLayout result;
        if (!result.load(data))
            return false;
        for (const auto& id :
             {roles.panel, roles.name, roles.words, roles.next, roles.replies, roles.item, roles.caption})
            if (!result.contains(id))
                return false;
        layout = std::move(result);
        resetFocus();
        return true;
    }

    void fit(Region area, const Dialogue& story) {
        scale = layout.scale(std::max(.1f, std::min({1.f, area.w / referenceWidth, area.h / referenceHeight})));
        panel = widgets.place(roles.panel, layout.place(roles.panel, area, scale));
        next = widgets.place(roles.next, layout.place(roles.next, area, scale));
        name = widgets.place(roles.name, layout.place(roles.name, area, scale));
        words = widgets.place(roles.words, layout.place(roles.words, area, scale));
        replies = widgets.place(roles.replies, layout.place(roles.replies, area, scale));
        const auto& group = layout[roles.replies];
        auto& item = layout[roles.item];
        int count = story.active() ? int(story.choices()) : 0;
        options.resize(count);
        highlights.resize(count);
        for (int i = 0; i < count; ++i) {
            options[i] = group.row(replies, i, count, item.sizeDelta[1], scale);
            if (size_t(i) < keys.size()) options[i] = widgets.place(keys[i].item, options[i]);
        }
    }

    void update(Dialogue& story, const DialogueInput& c, bool canTalk, Region area, float dt) {
        bool moved = mouseX != c.x || mouseY != c.y;
        mouseX = c.x;
        mouseY = c.y;
        if (c.language) {
            story.switchLanguage();
            return;
        }
        if (!story.active()) {
            scale =
                layout.scale(std::max(.1f, std::min({1.f, area.w / referenceWidth, area.h / referenceHeight})));
            options.clear();
            resetFocus();
            if (canTalk && (c.use || (c.click && area.hit(c.x, c.y))))
                story.start();
            return;
        }
        if (c.cancel) {
            story.close();
            resetFocus();
            return;
        }
        if (!widgets.visible() || !widgets.enabled(roles.panel)) return;
        fit(area, story);
        if (moved || c.click || options.empty())
            keyboardFocus = false;
        if (!options.empty() && (c.down || c.up)) {
            keyboardFocus = true;
            story.select(int(story.selected()) + c.down - c.up);
        }
        if (c.number >= 0 && c.number < int(options.size()) && enabled(c.number)) {
            story.select(c.number);
            story.advance();
            resetFocus();
            return;
        }
        hover = options.empty() && next.hit(c.x, c.y) && c.hover ? -1 : -2;
        for (int i = 0; i < int(options.size()); ++i) {
            if (enabled(i) && !keyboardFocus && c.hover && options[i].hit(c.x, c.y)) {
                hover = i;
                if (moved || c.click)
                    story.select(i);
            }
            float fade = layout[roles.item].fade;
            float speed = fade > 0 ? dt / fade : 1.f;
            bool lit = hover == i || (keyboardFocus && i == int(story.selected()));
            highlights[i] = std::clamp(highlights[i] + (lit ? speed : -speed), 0.f, 1.f);
        }
        if (c.click)
            pressed = hover;
        bool advance = c.use || (c.release && pressed != -2 && pressed == hover);
        if (c.release || !c.downMouse)
            pressed = -2;
        if (advance && (options.empty() ? widgets.enabled(roles.next) : enabled(story.selected()))) {
            if (c.release && hover >= 0)
                story.select(hover);
            story.advance();
            resetFocus();
        }
    }

    void draw(WidgetCanvas& ui, const Dialogue& story) {
        widgets.show(story.active());
        if (!story.active() || !widgets.visible() || !widgets.enabled(roles.panel)) return;
        fit(ui.area, story);
#if ALPHA_PLAY_MODULE
        PanelTrace::record(roles.panel, panel, scale);
        PanelTrace::record(roles.name, name, scale);
        PanelTrace::record(roles.words, words, scale);
        if (options.empty()) PanelTrace::record(roles.next, next, scale);
        else PanelTrace::record(roles.replies, replies, scale);
#endif
        auto text = [&](Region r, const std::string& key, const WidgetSpec& spec, std::string_view value) {
            auto label = widgets.caption(key, value, spec.color, spec.fontSize);
            ui.label(r, spec, label.text, scale, label.color, label.size);
        };
        auto* root = widgets.find(roles.panel);
        auto* group = root ? root->getComponent<Group>() : nullptr;
        ui.background(panel, layout[roles.panel], scale, 0xffffffff, group ? group->background : layout[roles.panel].color);
        if (options.empty()) {
            auto* button = widgets.button(roles.next);
            ui.background(next, layout[roles.next], scale, 0xffffffff, button ? button->normal : layout[roles.next].color);
        }
        text(name, roles.name, layout[roles.name], story.line().speaker + ":");
        text(words, roles.words, layout[roles.words], story.text());
        const auto& item = layout[roles.item];
        const auto& caption = layout[roles.caption];
        for (int i = 0; i < int(options.size()); ++i) {
            const bool shared = size_t(i) < keys.size();
            auto* button = shared ? widgets.button(keys[i].item) : nullptr;
            auto color = WidgetCanvas::blend(button ? button->normal : item.normal,
                hover == i ? (button ? button->highlight : item.highlighted) : item.selected, highlights[i]);
            if (pressed == i) color = button ? button->active : item.pressed;
            if (button) {
                button->focused = keyboardFocus && i == int(story.selected());
                button->hovered = hover == i;
                button->pressed = pressed == i;
                if (!button->interactable) color = button->disabled;
            }
            auto label = caption.resolve(options[i], scale);
            if (shared) label = widgets.place(keys[i].caption, label);
#if ALPHA_PLAY_MODULE
            PanelTrace::record(roles.item, options[i], scale, replies.trace);
            PanelTrace::record(roles.caption, label, scale, options[i].trace);
#endif
            ui.background(options[i], item, scale, color);
            text(label, shared ? keys[i].caption : roles.caption, caption, story.line().replies[i].text);
        }
    }
};
}
