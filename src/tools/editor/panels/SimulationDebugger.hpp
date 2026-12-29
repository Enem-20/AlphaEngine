#pragma once

#include "DebugDrawPanel.hpp"
#include "ScrollBar.hpp"
#include "TextInput.hpp"
#include <Alpha/Engine/Authoring/SimulationInfo.hpp>
#include <charconv>

namespace Editor {
class SimulationDebugger {
    using Info = Alpha::Engine::Authoring::SimulationInfo;
    using Draw = Alpha::Engine::Authoring::DebugDraw;
    static constexpr int row = 24;
    CodeDocument input_;
    ScrollBar scroll_;
    int left_{}, first_{};
    bool typing_{}, submit_{}, dragging_{};
    unsigned preview_{};
    std::string error_;

    void result(Status status) {
        blur();
        if (!status) {
            error_ = status.error();
            return;
        }
        error_.clear();
        input_ = {};
        left_ = 0;
    }
    void go(const Info& info, Runtime& runtime, auto& play) {
        unsigned target{};
        const auto& text = input_.text;
        const auto end = text.data() + text.size();
        const auto [p, ec] = std::from_chars(text.data(), end, target);
        if (ec != std::errc{} || p != end || target > info.total) {
            error_ = "Enter a tick from 0 to " + std::to_string(info.total) + ".";
            return;
        }
        result(play.seekSimulation(runtime, target));
    }
    void timeline(Surface& ui, Box box, const Info& info, Runtime& runtime, auto& play) {
        const bool enabled = info.total && !info.seeking;
        const int x = box.x + 4, y = box.y + box.h / 2, width = box.w - 9;
        auto position = [&](unsigned tick) {
            return x + (info.total ? int(double(std::min(tick,info.total)) * width / info.total + .5) : 0);
        };
        if (enabled) ui.cursor(box, CursorShape::ResizeHorizontal);
        if (enabled && ui.click(box)) {
            play.paused = true;
            play.step = false;
            dragging_ = true;
            preview_ = info.tick;
        }
        if (!enabled || (!ui.mouse.down && !ui.mouse.pressed && !ui.mouse.released)) dragging_ = false;
        if (dragging_) {
            const int pointer = int(ui.mouse.x);
            if (pointer != position(preview_)) {
                const auto fraction = std::clamp(double(pointer - x) / width, 0., 1.);
                preview_ = unsigned(fraction * info.total + .5);
            }
            // Restart only once, even when a drag crosses hundreds of ticks.
            if (ui.mouse.released || !ui.mouse.down) result(play.seekSimulation(runtime, preview_));
        }
        const int head = position(info.tick);
        ui.fill({x,y-2,width,5},Palette::field);
        ui.fill({x,y-2,head-x,5},Palette::accent);
        const auto target = dragging_ ? preview_ : info.seeking ? info.target : info.tick;
        ui.fill({position(target)-4,y-7,9,15},!enabled ? Palette::disabled :
                dragging_ || ui.hover(box) ? Palette::heading : Palette::focus);
        if (info.mismatch) ui.fill({position(info.mismatch)-1,y-8,3,17},Palette::error);
    }
    static void overlay(Surface& ui, Box b, DebugDrawPanel& geometry, Draw::Layer layer, std::string_view title) {
        if (ui.click(b)) geometry.toggle(layer);
        if (ui.hover(b)) ui.fill(b, Palette::hover);
        const bool on = geometry.enabled(layer);
        const Box mark{b.x+2,b.y+3,16,16};
        ui.fill(mark,on ? Palette::accent : Palette::inset);
        ui.outline(mark,on ? Draw::color(layer) : Palette::divider);
        if (on) ui.text(mark,"x",Palette::text,true);
        ui.text({b.x+23,b.y,b.w-23,b.h},title);
    }
    void status(Surface& ui, Box bar, const Info& info, bool paused) const {
        if (!error_.empty() && !dragging_) {
            ui.text(bar,error_,Palette::error);
            return;
        }
        std::string text = dragging_ ? "Go to " + std::to_string(preview_) :
                           info.seeking ? "Seeking " + std::to_string(info.target) :
                           info.mismatch ? "Mismatch " + std::to_string(info.mismatch) :
                           info.recording ? "Recording" : info.replaying ? "Replay" : "Live";
        if (paused && !info.seeking && !dragging_ && bar.w >= 235) text += "  /  Paused";
        if (bar.w >= 155 && (info.recording || info.replaying)) text += "    Tick " + std::to_string(info.tick);
        if (bar.w >= 260 && info.total) text += " / " + std::to_string(info.total);
        if (bar.w >= 400 && info.hz) text += "    " + std::to_string(info.hz) + " Hz";
        ui.text(bar,text,info.mismatch ? Palette::error : info.recording ? Palette::warning : Palette::heading);
    }
    std::string message(const Info& info) const {
        if (!error_.empty()) return error_;
        if (info.mismatch)
            return "Tick " + std::to_string(info.mismatch) + "  " + std::string(info.reason) +
                   "  Expected " + std::to_string(info.expected) + "  Actual " + std::to_string(info.actual);
        if (!info.reason.empty()) return std::string(info.reason);
        if (info.recording && info.capacity && info.total >= info.capacity) return "Recording full. Replay or clear it.";
        if (info.recording) return "Recorded " + std::to_string(info.total) + " of " + std::to_string(info.capacity) + " ticks.";
        if (info.replaying && info.tick == info.total) return "Replay complete.";
        if (!info.total) return "Record a run to rewind or replay it.";
        return "Drag the slider or enter a tick and press Enter.";
    }
    void body(Surface& ui, Box area, int width, int controls, std::string_view note, bool warning, auto draw) {
        std::vector<std::string_view> lines;
        while (!note.empty()) {
            auto line = TextInput::visibleText({0,0,width,row},note);
            if (line.size() < note.size()) {
                const auto split = line.rfind(' ');
                if (split != line.npos) line = line.substr(0,split);
            }
            lines.push_back(line);
            note.remove_prefix(line.size());
            while (!note.empty() && (note.front() == ' ' || note.front() == '\n' || note.front() == '\r'))
                note.remove_prefix(1);
        }
        const int height = controls + int(lines.size()) * row;
        if (!dragging_) first_ += ui.scroll(area);
        scroll_.vertical(ui,area,std::max(1,(area.h+3)/row),height/row,first_);
        ui.region({area.x+2,area.y,width,area.h},0,first_*row,width,height,[&] {
            draw();
            for (auto line : lines) {
                TextInput::value(ui,{0,controls,width,row-3},line,warning ? Palette::error : Palette::secondary);
                controls += row;
            }
        });
    }

  public:
    bool typing() const { return typing_; }
    void blur() { typing_ = submit_ = dragging_ = false; }
    void events(const std::vector<TextInput::Input>& input, Window* window) {
        for (const auto& event : input) {
            if (!typing_) return;
            const auto key = event.key.scancode;
            if (key == Key::Escape) return result({});
            if (key == Key::Enter || key == Key::NumpadEnter) {
                submit_ = true;
                return;
            }
            error_.clear();
            if (!event.text.empty()) TextInput::insert(input_, event.text, true);
            else (void)TextInput::edit(input_, event.key, window, true);
        }
    }
    void draw(Surface& ui, Box bar, Box area, Runtime& runtime, auto& play, DebugDrawPanel& geometry) {
        ui.fill(area,Palette::panel);
        const bool playing = play.playing();
        const auto info = playing ? play.simulation() : Info{};
        const int width = area.w - ScrollBar::thickness - 4;
        if (!info.available) {
            blur();
            ui.text(bar,playing ? "Unavailable" : "Stopped",Palette::secondary);
            const auto hint = !playing ? "Start Play to record a simulation." :
                "Add set(ALPHA_GAME_FIXED_HZ 60) to game.features.cmake and rebuild the Play module.";
            body(ui,area,width,0,hint,false,[] {});
            return;
        }
        const bool seek = info.total && !info.seeking;
        const bool advance = !info.seeking && !info.atEnd();
        int x = 0, y = 0;
        auto newline = [&] { x = 0; y += row; };
        auto next = [&](int w) {
            if (x && x+w > width) newline();
            Box b{x,y,w,row-3};
            x += w+4;
            return b;
        };
        const auto record = next(128), replay = next(61), live = next(90);
        if (x+176 > width && width >= 176) newline();
        const auto pause = next(68), back = next(51), step = next(49);
        const bool inlineLayers = x+193 <= width && !geometry.selectedOnly();
        Box colliders{}, paths{};
        auto layers = [&] { colliders = next(89); paths = next(100); };
        if (inlineLayers) layers();
        newline();
        const auto slider = next(width < 230 ? width : width-144);
        const auto field = next(99), goButton = next(37);
        if (!inlineLayers) layers();
        const auto selection = geometry.selectedOnly() ? next(118) : Box{};
        const bool warning = !error_.empty() || info.mismatch || !info.reason.empty();
        body(ui,area,width,y+row,message(info),warning,[&] {
            if (ui.button(record,"Restart & record",info.recording,!info.seeking)) result(play.recordSimulation(runtime));
            if (ui.button(replay,"Replay",info.replaying,seek)) result(play.replaySimulation(runtime));
            if (ui.button(live,"Live & clear",false,info.total || info.recording)) result(play.endSimulation());
            if (ui.button(pause,play.paused ? "Resume" : "Pause",play.paused,advance)) play.paused = !play.paused;
            if (ui.button(back,"Back",false,seek && info.tick)) result(play.seekSimulation(runtime,info.tick-1));
            if (ui.button(step,"Step",false,advance)) play.paused = play.step = true;
            timeline(ui,slider,info,runtime,play);
            if (seek) {
                if (ui.click(field)) {
                    play.paused = true;
                    play.step = false;
                }
                typing_ = TextInput::field(ui,field,input_,left_,typing_,"Tick",true);
            } else {
                blur();
                ui.fill(field,Palette::field);
                TextInput::value(ui,field,"Tick",Palette::disabled);
            }
            if (ui.button(goButton,"Go",false,seek) || std::exchange(submit_,false)) go(info,runtime,play);
            overlay(ui,colliders,geometry,Draw::Colliders,"Colliders");
            overlay(ui,paths,geometry,Draw::Paths,"NPC paths");
            if (selection.w) ui.text(selection,"Selected only",Palette::warning);
        });
        status(ui,bar,info,play.paused);
    }
};
}
