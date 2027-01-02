#pragma once

#include "CodeDebugger.hpp"
#include "DebugDrawPanel.hpp"
#include "EcsPanel.hpp"
#include "FrameDebugger.hpp"
#include "SimulationDebugger.hpp"
#include "AiDebugger.hpp"

namespace Editor {
class DebugTools {
    enum Tab { Entities, Systems, Frame, Draw, Code, Simulation, Agents };
    Tab tab_{Entities};
    DropdownButton tools_;
    FrameDebugger frame_;
    SimulationDebugger simulation_;
    AiDebugger agents_;

    void select(Tab tab) {
        tab_ = tab;
        if (tab_ != Entities) ecs.blur();
        if (tab_ != Simulation) simulation_.blur();
        if (tab_ != Frame) frame_.close();
    }
public:
    CodeDebugger code;
    DebugDrawPanel geometry;
    EcsPanel ecs;

    bool typing() const { return ecs.typing() || simulation_.typing(); }
    void blur() {
        ecs.blur();
        simulation_.blur();
    }
    void events(const std::vector<TextInput::Input>& input, Window* window) {
        if (tab_ == Simulation) simulation_.events(input, window);
        else ecs.events(input, window);
    }

    void beginFrame() {
        tools_.beginFrame();
        code.beginFrame();
    }
    bool choosing() const { return tools_.active() || code.choosing(); }
    void drawMenus(Surface& ui, Window* window) {
        if (int next = tools_.draw(ui,window); next >= 0) select(Tab(next));
        code.drawMenus(ui,window);
    }
    bool show(std::string_view key) {
        if (key == "ECSDebugger") select(Entities);
        else if (key == "FrameDebugger") select(Frame);
        else if (key == "DebugDraw") select(Draw);
        else if (key == "CodeDebugger") select(Code);
        else if (key == "SimulationDebugger") select(Simulation);
        else if (key == "AIDebugger") select(Agents);
        else return false;
        return true;
    }
    void stopPlay() {
        frame_.close();
        ecs.reset();
        agents_ = {};
        simulation_ = {};
        geometry.clear();
    }
    Status tick(Runtime& runtime, auto& play, auto fallback) {
        if (frame_.displayed() && play.playing()) geometry.clear();
        auto scope = frame_.frame(runtime,play.playing(),play.paused && !play.step);
        auto result = geometry.current() ? play.tick(runtime,geometry.current(),fallback) : play.tick(runtime);
        if (result && frame_.captured()) play.paused = true;
        return result;
    }
    void draw(Surface& ui, Box box, Window* window, Runtime& runtime, auto& play, bool custom,
              bool available, bool building, auto start, auto open, const PlayApi* catalog = nullptr) {
        if (box.w < 160 || box.h < 48) {
            blur();
            return;
        }
        ui.region(box,0,0,box.w,box.h,[&] {
            static constexpr std::string_view titles[]{"Entities","Systems","Frame","Draw","Code","Simulation","AI"};
            const Box selector{3,1,box.w < 430 ? 86 : 110,21};
            const int x = selector.x + selector.w + 6;
            const Box toolbar{x,selector.y,box.w-x-3,selector.h};
            const Box area{3,25,box.w-6,box.h-26};
            tools_.button(ui,selector,titles,tab_,tab_ == Simulation && box.w < 430 ? "Sim" : "",false);
            switch (tab_) {
            case Entities:
            case Systems: ecs.draw(ui,toolbar,area,window,runtime,play,tab_==Systems,catalog); break;
            case Frame: frame_.draw(ui,toolbar,area,window,play.playing()); break;
            case Draw: geometry.draw(ui,toolbar,area,play.playing(),custom); break;
            case Code: code.draw(ui,toolbar,area,available,building,start,open); break;
            case Simulation: simulation_.draw(ui,toolbar,area,runtime,play,geometry); break;
            case Agents:
                if (auto target = agents_.draw(ui, toolbar, area, runtime, play, ecs, geometry)) {
                    ecs.focusEntity(target);
                    select(Entities);
                }
                break;
            }
        });
    }
};
}
