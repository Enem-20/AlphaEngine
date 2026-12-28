#pragma once

#include "CodeDebugToolbar.hpp"
#include "DebugGameView.hpp"
#include "ScrollBar.hpp"

namespace Editor {
class CodeDebugger {
    struct List {
        ScrollBar scroll;
        int first{};
        void draw(Surface& ui, Box area, std::string_view title, int count, auto row) {
            if (!title.empty()) ui.text({area.x+6,area.y,area.w-8,19},title,Palette::heading);
            area.y += 20;
            area.h -= 20;
            int rows = area.h / 19;
            if (rows <= 0) return;
            ui.fill(area,Palette::inset);
            first += ui.scroll(area);
            scroll.vertical(ui,area,rows,count,first);
            for (int i = first; i < std::min(first + rows,count); ++i) {
                Box box{area.x+2,area.y+(i-first)*19,area.w-4-ScrollBar::thickness,19};
                row(i,box);
            }
        }
    };
    List stack_, variables_, points_, expanded_;
    CodeDebugToolbar toolbar_;
    DropdownButton details_;
    std::string variable_;
    bool showPoints_{};

    static bool entry(Surface& ui, Box box, std::string_view text, bool selected = false) {
        if (selected || ui.hover(box)) ui.fill(box,selected ? Palette::selection : Palette::hover);
        ui.text({box.x+4,box.y,box.w-6,box.h},text,Palette::text);
        return ui.click(box);
    }
    void points(Surface& ui, Box box, auto open, bool header = true) {
        int count = 0;
        for (auto& [path,lines] : session.markers.points) count += int(lines.size());
        auto it = session.markers.points.begin();
        int base = 0;
        NativeDebugger::Breakpoint remove;
        const auto title = box.w >= 265 ? "Breakpoints    Ctrl+F9" : "Breakpoints";
        points_.draw(ui,box,header ? title : "",count,[&](int i, Box b) {
            while (i >= base + int(it->second.size())) {
                base += int(it->second.size());
                ++it;
            }
            const auto& file = it->first;
            int line = *std::next(it->second.begin(),i-base);
            b.w -= 23;
            if (entry(ui,b,std::to_string(line) + "   " + file.filename().string())) open(file,line);
            if (ui.button({b.x+b.w,b.y,22,b.h},"-")) remove = {file,line};
        });
        if (remove.line) session.markers.toggle(remove.file, remove.line);
    }
    void locals(Surface& ui, Box box, const std::vector<NativeDebugger::Variable>& vars) {
        auto selected = std::ranges::find(vars,variable_,&NativeDebugger::Variable::name);
        if (selected == vars.end()) variable_.clear();
        if (variable_.empty()) {
            variables_.draw(ui,box,"Locals",int(vars.size()),[&](int i, Box b) {
                if (entry(ui,b,vars[i].name + " = " + vars[i].value)) {
                    variable_ = vars[i].name;
                    expanded_ = {};
                }
            });
            return;
        }
        if (ui.click({box.x,box.y,box.w,20})) variable_.clear();
        const auto& text = selected->value;
        const auto width = std::max(1,(box.w-10-ScrollBar::thickness)/9);
        std::vector<std::string_view> rows;
        for (std::size_t from = 0; from < text.size();) {
            std::size_t end = from;
            for (int i = 0; i < width && end < text.size(); ++i) {
                ++end;
                while (end < text.size() && (text[end]&0xc0)==0x80) ++end;
            }
            rows.push_back(std::string_view(text).substr(from,end-from));
            from = end;
        }
        expanded_.draw(ui,box,"< Locals   /   " + selected->name,int(rows.size()),[&](int i, Box b) {
            ui.text(b,rows[i],Palette::text,false,true);
        });
    }
    void details(Surface& ui, Box area, auto open) {
        if (!session.paused()) {
            variable_.clear();
            showPoints_ = false;
            points(ui,area,open);
            return;
        }
        const bool narrow = area.w < 740;
        const int w = area.w / (narrow ? 2 : 3);
        Box left{area.x,area.y,w-1,area.h};
        if (!narrow) points(ui,left,open);
        session.visit([&](auto& d) {
            const auto& frames = d.frames();
            Box stack{narrow ? area.x : area.x+w,area.y,w-1,area.h};
            if (narrow) {
                static constexpr std::string_view sections[]{"Call stack","Breakpoints"};
                const auto caption = stack.w < 110 ? (showPoints_ ? "Breaks" : "Stack") : "";
                details_.button(ui,{stack.x,stack.y,std::min(stack.w,148),19},sections,showPoints_,caption,false);
            }
            if (narrow && showPoints_) points(ui,left,open,false);
            else stack_.draw(ui,stack,narrow ? "" : "Call stack",int(frames.size()),[&](int i, Box b) {
                const auto& f = frames[i];
                const auto line = f.line > 0 ? std::to_string(f.line) + "   " : "";
                auto text = line + f.file.filename().string() + "   " + f.function;
                if (entry(ui,b,text,d.selectedFrame()==f.level)) {
                    variable_.clear();
                    variables_ = {};
                    session.select(i,open);
                }
            });
            const int start = stack.x+w;
            locals(ui,{start,area.y,area.x+area.w-start,area.h},d.locals());
        });
    }
public:
    DebugSession session;
    DebugGameView game;
    DebugLaunch launch;
    void beginFrame() {
        toolbar_.beginFrame();
        details_.beginFrame();
    }
    bool choosing() const { return toolbar_.choosing() || details_.active(); }
    void drawMenus(Surface& ui, Window* window) {
        toolbar_.drawMenus(ui,window,session,launch);
        if (const int section = details_.draw(ui,window); section >= 0)
            showPoints_ = section == 1;
    }
    bool keys(Window& window, auto start, auto toggle) {
        using K = Alpha::Engine::Key;
        if (!window.isKeyPressed(K::F5) && !window.isKeyPressed(K::F9) &&
            !window.isKeyPressed(K::F10) && !window.isKeyPressed(K::F11)) return false;
        auto input = window.input();
        if (!input) return false;
        for (const auto& event : input->events) {
            if (event.type != InputEventType::KeyDown || event.repeat) continue;
            const bool shift = hasModifier(event.modifiers,KeyModifier::Shift);
            if (event.key == K::F9 && hasModifier(event.modifiers,KeyModifier::Control)) toggle();
            else if (event.key == K::F5) {
                if (shift) session.requestStop();
                else if (!session.active()) start();
                else if (session.paused()) session.resume();
            } else if (!session.active()) continue;
            else if (event.key == K::F10) session.stepOver();
            else if (event.key == K::F11) {
                if (shift) session.stepOut();
                else session.stepIn();
            } else continue;
            return true;
        }
        return false;
    }
    void draw(Surface& ui, Box toolbar, Box area, bool available, bool building, auto start, auto open) {
        toolbar_.draw(ui,toolbar,session,launch,available,building,start);
        if (area.h >= 20) details(ui,area,open);
    }
};
}
