#pragma once

#include "InputActionFiles.hpp"
#include "TextInput.hpp"

namespace Editor {
class InputActionsStudio {
    using Map = InputActions;
    using Row = Map::Binding;
    enum class Edit { None, Name, Context, Key };
    InputActionFiles files_;
    Map actions_;
    CodeDocument name_, context_;
    Edit editing_{};
    unsigned selected_{};
    int first_{}, left_{}, contextLeft_{};
    bool active_{}, dirty_{}, confirm_{}, error_{};
    std::string message_;

    Row& selected() { return actions_.rows[selected_]; }
    void select(unsigned index) {
        selected_ = index;
        editing_ = {};
        left_ = contextLeft_ = 0;
        name_ = {};
        context_ = {};
        name_.text = selected().action;
        context_.text = selected().context;
    }
    void changed() {
        dirty_ = true;
        error_ = false;
        message_.clear();
    }
    void save() {
        editing_ = {};
        auto status = files_.save(actions_);
        error_ = !status;
        message_ = status ? "Saved game.inputs.json and src/GameInputActions.hpp" : status.error();
        if (status) dirty_ = confirm_ = false;
    }
    void process(const std::vector<TextInput::Input>& events, Window* window) {
        for (const auto& input : events) {
            if (editing_ == Edit::None) return;
            const auto key = input.key.scancode;
            if (editing_ == Edit::Key) {
                if (key == Key::Unknown || input.key.repeat) continue;
                if (unsigned(key) >= Map::keys.size() || Map::keys[unsigned(key)].empty()) {
                    error_ = true;
                    message_ = "Unsupported key. Press another key or click Cancel.";
                    continue;
                }
                selected().key = unsigned(key);
                changed();
                editing_ = {};
                return;
            }
            if (key == Key::Enter || key == Key::NumpadEnter || key == Key::Escape) {
                editing_ = {};
                return;
            }
            auto& field = editing_ == Edit::Name ? name_ : context_;
            auto& value = editing_ == Edit::Name ? selected().action : selected().context;
            if (!input.text.empty()) TextInput::insert(field,input.text,true);
            else (void)TextInput::edit(field,input.key,window,true);
            if (value != field.text) {
                value = field.text;
                changed();
            }
        }
    }
    void editor(Surface& ui, int x, int width) {
        auto& entry = selected();
        ui.fill({x-12,44,width+24,297},Palette::panel);
        ui.text({x,52,width,21},"Action",Palette::heading);
        if (TextInput::field(ui,{x,75,width,25},name_,left_,editing_==Edit::Name,"Jump",true))
            editing_ = Edit::Name;
        ui.text({x,104,width,21},"Context",Palette::heading);
        if (TextInput::field(ui,{x,127,width,25},context_,contextLeft_,editing_==Edit::Context,"Game",true))
            editing_ = Edit::Context;
        auto cycle = [&](int y, std::string_view text, auto update) {
            if (ui.button({x,y,33,25},"<")) { update(-1); changed(); }
            ui.text({x+37,y,width-74,25},text,Palette::text,true);
            if (ui.button({x+width-33,y,33,25},">")) { update(1); changed(); }
        };
        cycle(162,"Player " + std::to_string(entry.player),[&](int direction) {
            entry.player = 1 + (int(entry.player)+7+direction)%8;
        });
        ui.text({x,195,width,21},"Keyboard",Palette::heading);
        const bool listening = editing_ == Edit::Key;
        if (ui.button({x,219,width-76,25},listening ? "Press a key" : Map::keys[entry.key],listening))
            editing_ = Edit::Key;
        if (ui.button({x+width-72,219,72,25},listening ? "Cancel" : "Clear")) {
            if (!listening) { entry.key = 0; changed(); }
            editing_ = {};
        }
        ui.text({x,252,width,21},"Gamepad",Palette::heading);
        cycle(276,Map::label(Map::Button(entry.pad)),[&](int direction) {
            const int index = int(std::ranges::find(Map::buttons,Map::Button(entry.pad)) - Map::buttons.begin());
            const int count = int(Map::buttons.size());
            entry.pad = unsigned(Map::buttons[(index + count + direction) % count]);
        });
        ui.text({x,307,width,25},"Click a key to rebind",Palette::secondary);
    }
    void table(Surface& ui, int width) {
        const int height = ui.height-158, column = (width-46)/4;
        ui.fill({10,44,width,height}, Palette::inset);
        auto row = [&](int y, auto action, auto context, auto player, auto key, auto button, unsigned color) {
            ui.text({17,y,column-6,24},action,color);
            ui.text({17+column,y,column-6,24},context,color);
            ui.text({17+2*column,y,35,24},player,color);
            ui.text({52+2*column,y,column-2,24},key,color);
            ui.text({52+3*column,y,column-2,24},button,color);
        };
        row(48,"Action","Context","P","Key","Pad",Palette::heading);
        const int visible = (height-33)/26;
        const int size = int(actions_.rows.size());
        first_ = std::clamp(first_+ui.scroll({10,44,width,height}),0,std::max(0,size-visible));
        for (int i = first_; i < std::min(first_+visible,size); ++i) {
            const auto& b = actions_.rows[i];
            Box area{12,75+(i-first_)*26,width-4,25};
            if (ui.click(area)) select(unsigned(i));
            if (selected_ == unsigned(i) || ui.hover(area))
                ui.fill(area,selected_ == unsigned(i) ? Palette::accent : Palette::hover);
            row(area.y,b.action,b.context,std::to_string(b.player),Map::keys[b.key],Map::label(Map::Button(b.pad)),Palette::text);
        }
        const int y = ui.height-105;
        if (ui.button({10,y,96,26},"New",false,size < int(Map::limit))) {
            actions_.rows.push_back({"NewAction",selected().context,selected().player});
            select(unsigned(size));
            first_ = std::max(0,size-visible+1);
            changed();
        }
        if (ui.button({112,y,96,26},"Duplicate",false,size < int(Map::limit))) {
            actions_.rows.push_back(selected());
            select(unsigned(size));
            first_ = std::max(0,size-visible+1);
            changed();
        }
        if (ui.button({214,y,96,26},"Remove",false,size > 1)) {
            actions_.rows.erase(actions_.rows.begin()+selected_);
            select(std::min(selected_,unsigned(size-2)));
            changed();
        }
        ui.text({322,y,width-320,26},std::to_string(actions_.rows.size()) + " bindings",Palette::secondary);
    }

public:
    Status open(const std::filesystem::path& root, const std::filesystem::path& path, StudioFiles& files) {
        if (auto s = files_.open(root,path,files,actions_); !s) return s;
        select(0);
        active_ = true;
        return {};
    }
    bool active() const { return active_; }
    bool dirty() const { return dirty_; }
    bool typing() const { return editing_ != Edit::None; }
    auto editPath() const { return files_.editPath(); }
    void draw(Surface& ui, const std::vector<TextInput::Input>& events, Window* window, float) {
        ui.fill({0,0,ui.width,ui.height},Palette::background);
        const bool escape = window && window->isKeyPressed(Key::Escape);
        if (confirm_) {
            ui.text({12,45,ui.width-24,25},"Save changed input actions?",Palette::heading);
            if (ui.button({12,80,88,25},"Save",true)) { save(); if (!dirty_) active_ = false; }
            if (ui.button({106,80,88,25},"Discard")) active_ = false;
            if (ui.button({200,80,88,25},"Cancel") || escape) confirm_ = false;
            if (error_) ui.text({12,120,ui.width-24,25},message_,Palette::error);
            return;
        }
        const bool focused = typing();
        process(events,window);
        if (ui.mouse.pressed && editing_ != Edit::Key) editing_ = {};
        ui.text({10,5,ui.width-202,25},dirty_ ? "Input Actions *" : "Input Actions",Palette::heading);
        if (ui.button({ui.width-188,5,94,25},"Save",true)) save();
        if (ui.button({ui.width-88,5,78,25},"Close") || (escape && !focused)) {
            editing_ = {};
            if (dirty_) confirm_ = true;
            else active_ = false;
            return;
        }
        if (ui.width < 780 || ui.height < 426) {
            ui.text({10,49,ui.width-20,26},"Resize the window to edit bindings (780 x 426).");
            return;
        }
        table(ui,ui.width-326);
        editor(ui,ui.width-284,260);
        ui.text({10,ui.height-67,ui.width-20,25},"Names start with A-Z. Use a different context to reuse a binding.",Palette::secondary);
        ui.text({10,ui.height-36,ui.width-20,25},message_.empty() ?
            "Save to generate src/GameInputActions.hpp. Include it in your input system." : message_,
            error_ ? Palette::error : Palette::text);
    }
};
}
