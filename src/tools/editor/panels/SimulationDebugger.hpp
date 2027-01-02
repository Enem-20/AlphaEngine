#pragma once

#include "DebugDrawPanel.hpp"
#include "EditorProject.hpp"
#include "ScrollBar.hpp"
#include "TextInput.hpp"
#include <Alpha/Engine/Authoring/SimulationInfo.hpp>
#include <charconv>

namespace Editor {
class SimulationDebugger {
    using Info = Alpha::Engine::Authoring::SimulationInfo;
    using Draw = Alpha::Engine::Authoring::DebugDraw;
    static constexpr int row = 24;
    CodeDocument input_, slot_, seed_;
    ScrollBar scroll_;
    int left_{}, slotLeft_{}, seedLeft_{}, first_{};
    bool typing_{}, naming_{}, seeding_{}, submit_{}, dragging_{}, overwrite_{};
    unsigned preview_{};
    std::string error_, notice_;

    void result(Status status) {
        blur();
        notice_.clear();
        overwrite_ = false;
        if (!status) {
            error_ = status.error();
            return;
        }
        error_.clear();
        input_ = {};
        left_ = 0;
    }
    static bool validSlot(std::string_view name) {
        return !name.empty() && name.size() <= 64 && std::ranges::all_of(name, [](char c) {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                   (c >= '0' && c <= '9') || c == '-' || c == '_';
        });
    }
    std::string slot() const { return slot_.text.empty() ? "replay" : slot_.text; }
    // Filesystem work is triggered only by explicit user actions.
    void browse(bool next) {
        result({});
        std::vector<std::string> names;
        std::error_code ec;
        const auto dir = project.root / "build/replays";
        for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
            const auto& path = it->path();
            if (path.extension() != ".areplay" || !std::filesystem::is_regular_file(it->symlink_status(ec))) continue;
            const auto stem = path.stem().u8string();
            std::string name(stem.begin(), stem.end());
            if (validSlot(name)) names.push_back(std::move(name));
        }
        if (ec && ec != std::errc::no_such_file_or_directory) return result(fail("Cannot list replays"));
        if (names.empty()) return result(fail("No recordings in build/replays"));
        std::ranges::sort(names);
        const auto key = slot();
        auto chosen = next ? std::upper_bound(names.begin(), names.end(), key)
                           : std::lower_bound(names.begin(), names.end(), key);
        if (!next) chosen = std::prev(chosen == names.begin() ? names.end() : chosen);
        slot_ = {};
        slotLeft_ = 0;
        slot_.text = chosen == names.end() ? names.front() : *chosen;
        notice_ = "Selected build/replays/" + slot_.text + ".areplay";
    }
    void archive(auto& play, bool write) {
        auto name = slot();
        if (!validSlot(name)) return result(fail("Use 1-64 letters A-Z, digits, _ or - for the replay name"));
        const auto relative = "build/replays/" + name + ".areplay";
        const auto path = project.root / relative;
        if (write) {
            std::error_code ec;
            auto file = std::filesystem::symlink_status(path, ec);
            if (ec && ec != std::errc::no_such_file_or_directory) return result(fail("Cannot check replay path"));
            if (std::filesystem::exists(file)) {
                if (!std::filesystem::is_regular_file(file)) return result(fail("Expected a regular replay file"));
                if (!overwrite_) {
                    result({});
                    overwrite_ = true;
                    notice_ = "Replace " + relative + "?";
                    return;
                }
            }
        }
        result(write ? play.saveSimulation(path) : play.loadSimulation(path));
        if (error_.empty()) notice_ = (write ? "Saved " : "Loaded ") + relative;
    }
    void record(Runtime& runtime, auto& play) {
        unsigned seed{1};
        if (!seed_.text.empty()) {
            const auto begin = seed_.text.data(), end = begin + seed_.text.size();
            const auto [p, ec] = std::from_chars(begin, end, seed);
            if (ec != std::errc{} || p != end) return result(fail("Enter a seed from 0 to 4294967295"));
        }
        result(play.recordSimulation(runtime, seed));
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
        if (!notice_.empty()) return notice_;
        if (info.recording && info.capacity && info.total >= info.capacity) return "Recording full. Replay or clear it.";
        if (info.recording) return "Recorded " + std::to_string(info.total) + " of " + std::to_string(info.capacity) + " ticks.";
        if (info.replaying && info.tick == info.total) return "Replay complete.";
        if (!info.total) return "Record a run or load a file from build/replays.";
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
    bool typing() const { return typing_ || naming_ || seeding_; }
    void blur() { typing_ = naming_ = seeding_ = submit_ = dragging_ = false; }
    void events(const std::vector<TextInput::Input>& input, Window* window) {
        for (const auto& event : input) {
            if (!typing()) return;
            const auto key = event.key.scancode;
            if (key == Key::Escape) return result({});
            if (key == Key::Enter || key == Key::NumpadEnter) {
                if (naming_ || seeding_) return blur();
                submit_ = true;
                return;
            }
            error_.clear();
            notice_.clear();
            overwrite_ = false;
            auto& entry = naming_ ? slot_ : seeding_ ? seed_ : input_;
            if (!event.text.empty()) TextInput::insert(entry, event.text, true);
            else (void)TextInput::edit(entry, event.key, window, true);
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
        newline();
        const auto slotName = next(std::min(width, 156)), prev = next(28), following = next(28);
        const auto save = next(86), load = next(68);
        if (x+160 > width && width >= 160) newline();
        const auto seedLabel = next(42), seedField = next(106);
        const auto current = info.recording || info.replaying ? next(112) : Box{};
        const bool warning = !error_.empty() || info.mismatch || !info.reason.empty();
        body(ui,area,width,y+row,message(info),warning,[&] {
            if (ui.button(record,"Restart & record",info.recording,!info.seeking)) this->record(runtime, play);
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
                typing_ = submit_ = dragging_ = false;
                ui.fill(field,Palette::field);
                TextInput::value(ui,field,"Tick",Palette::disabled);
            }
            if (ui.button(goButton,"Go",false,seek) || std::exchange(submit_,false)) go(info,runtime,play);
            overlay(ui,colliders,geometry,Draw::Colliders,"Colliders");
            overlay(ui,paths,geometry,Draw::Paths,"NPC paths");
            if (selection.w) ui.text(selection,"Selected only",Palette::warning);
            if (ui.mouse.pressed && !ui.hover(save)) overwrite_ = false;
            if (ui.click(slotName)) {
                play.paused = true;
                play.step = false;
                notice_.clear();
            }
            naming_ = TextInput::field(ui,slotName,slot_,slotLeft_,naming_,"replay",true);
            if (ui.button(prev,"<",false,!info.seeking)) browse(false);
            if (ui.button(following,">",false,!info.seeking)) browse(true);
            if (ui.button(save,overwrite_ ? "Replace?" : "Save",false,seek)) archive(play,true);
            if (ui.button(load,"Load",false,!info.seeking)) archive(play,false);
            ui.text(seedLabel,"Seed",Palette::secondary);
            seeding_ = TextInput::field(ui,seedField,seed_,seedLeft_,seeding_,"1",true);
            if (current.w) ui.text(current, "Run " + std::to_string(info.seed), Palette::secondary);
        });
        status(ui,bar,info,play.paused);
    }
};
}
