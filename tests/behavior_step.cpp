#include "Check.hpp"
#include <Alpha/Engine/BehaviorTrace.hpp>
#if ALPHA_EDITOR_NODE_INSPECTOR
#include "BehaviorPause.hpp"
#include <SDL3/SDL.h>
#endif

namespace {
using Trace = Alpha::Engine::BehaviorTrace;
using Command = Trace::Command;
using Output = Trace::Output;
using Break = Trace::Break;
unsigned visits{}, commits{};

Trace::Decision stopAtNode(std::uint64_t graph, const Trace::Sample* sample, Output type) noexcept {
    CHECK(graph == 17 && sample && sample->index == 3 && !commits);
    switch (++visits) {
    case 1:
        CHECK(type == Output::Integer && sample->breakNode == 1 && sample->breakValue == 5);
        CHECK(!sample->hit(2) && sample->count == 2);
        return {Command::Step, true, 7};
    case 2:
        CHECK(type == Output::Float && sample->breakNode == 2 && sample->breakValue == 14);
        CHECK(sample->replaced(1) && sample->steps[1].value == 7);
        return {Command::Step, true, 2.5};
    case 3:
        CHECK(type == Output::Boolean && sample->breakNode == 3 && sample->breakValue == 1);
        return {Command::Continue, true, 2}; // invalid boolean leaves original value
    default:
        CHECK(visits == 4 && type == Output::Integer && sample->breakNode == 1 && sample->breakValue == 6);
        return {Command::Detach, true, 1.5}; // fractional integer rejected
    }
}

#if ALPHA_EDITOR_NODE_INSPECTOR
SDL_WindowID inspectorWindow{};
void send(SDL_Scancode code) {
    SDL_Event event{};
    event.type = SDL_EVENT_KEY_DOWN;
    event.key.windowID = inspectorWindow;
    event.key.scancode = code;
    CHECK(SDL_PushEvent(&event));
}
bool SDLCALL onShow(void*, SDL_Event* event) {
    if (event->type == SDL_EVENT_WINDOW_SHOWN && !inspectorWindow) {
        inspectorWindow = event->window.windowID;
        send(SDL_SCANCODE_7);
        send(SDL_SCANCODE_F10);
    }
    return true;
}
void checkWindow() {
    using namespace Editor::Behavior;
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    auto* window = SDL_CreateWindow("Play", 700, 500, 0);
    CHECK(window && SDL_GetKeyboardFocus() == window);
    CHECK(SDL_AddEventWatch(onShow, nullptr));
    SDL_Event pending{};
    pending.type = SDL_EVENT_USER;
    CHECK(SDL_PushEvent(&pending));
    Graph graph;
    graph.nodes = {{Constant}, {Add, 0, 0, {0, 0, -1}}, {Write, 0, 0, {1, -1, -1}, "Stats.hp"}};
    auto& recorder = Trace::recorder();
    recorder.arm(13, -1, Break::Executed, 0, attachPauseWindow(13, graph));
    {
        Trace trace{13, 4};
        float value = 3;
        trace.inspect(0, value);
        CHECK(value == 7 && inspectorWindow);
        send(SDL_SCANCODE_F5);
        float sum = value + value;
        trace.inspect(1, sum);
        CHECK(sum == 14 && recorder.recording(13) && !recorder.takePause());
        trace.mark(2, sum);
    }
    CHECK(SDL_HasEvent(SDL_EVENT_USER));
    SDL_RemoveEventWatch(onShow, nullptr);
    SDL_DestroyWindow(window);
    SDL_Quit();
    CHECK(!NodeEdit{Output::Integer, "1.2"}.submit(Command::Step));
    CHECK(!NodeEdit{Output::Double, "nan"}.submit(Command::Continue));
    CHECK(!NodeEdit{Output::Float, "123a"}.submit(Command::Step));
    CHECK(NodeEdit{Output::Float, "-1e2"}.submit(Command::Step)->value == -100);
    CHECK(!NodeEdit{Output::Float, "1.5"}.submit(Command::Detach)->replace);
}
#endif
} // namespace

int main() {
    static_assert(sizeof(Trace::Recorder) < sizeof(Trace::Sample));
    auto& recorder = Trace::recorder();
    CHECK(!recorder.recent(17, 0) && !recorder.begin(17, 3));
    recorder.arm(17, -1, Break::Zero, Trace::nodeLimit, stopAtNode);
    CHECK(!recorder.recording(17) && !recorder.live());
    recorder.arm(11, -1);
    auto* first = recorder.begin(11, 0);
    CHECK(first);
    for (unsigned i = 1; i <= 16; ++i) CHECK(recorder.begin(11, i));
    recorder.stop();
    CHECK(recorder.size(11) == 16 && recorder.recent(11, 0) == first);
    CHECK(first->index == 16 && recorder.recent(11, 15)->index == 1 && !recorder.recent(11, 16));
    recorder.arm(17, 3, Break::Nonzero, 1, stopAtNode);
    CHECK(!recorder.recent(11, 0) && !recorder.recent(17, 0));
    CHECK(!recorder.begin(17, 2) && !recorder.begin(16, 3));
    {
        Trace trace{17, 3};
        trace.mark(1, 0);
        int value = 5;
        trace.inspect(1, value);
        CHECK(value == 7 && visits == 1);
        float doubled = value * 2.f;
        trace.inspect(2, doubled);
        CHECK(doubled == 2.5f && visits == 2);
        bool enabled = doubled > 2;
        trace.inspect(3, enabled);
        CHECK(enabled && visits == 3);
        trace.mark(5, 1);
        trace.mark(1, 0);
        CHECK(visits == 3);
        value = 6;
        trace.inspect(1, value);
        CHECK(value == 6 && visits == 4);
        ++commits;
        trace.mark(6, value);
    }
    auto* sample = recorder.recent(17, 0);
    CHECK(sample && sample->count == 7 && !sample->hit(6));
    CHECK(!sample->replaced(3) && !sample->replaced(6) && sample->replaced(2));
    CHECK(!recorder.recording(17) && recorder.takeWait() && !recorder.takeWait() && !recorder.takePause());
    recorder.arm(18, -1, Break::Executed, 0, [](auto key, const Trace::Sample* frame, Output type) noexcept {
        CHECK(key == 18);
        ++visits;
        if (!frame) return Trace::Decision{};
        CHECK(type == Output::ReadOnly);
        return Trace::Decision{Command::Step, true, 999};
    });
    {
        Trace trace{18, 7};
        trace.mark(0, 10);
        CHECK(!recorder.takePause());
    }
    CHECK(visits == 6 && recorder.takePause() && !recorder.takePause());
    CHECK(recorder.recent(18, 0)->values[0] == 10 && !recorder.begin(18, 8));
    recorder.arm(19, 0, Break::Zero, 255, [](auto, const Trace::Sample* frame, Output type) noexcept {
        CHECK(frame && frame->omitted == 1 && type == Output::Double);
        return Trace::Decision{Command::Pause, true, 9.25};
    });
    {
        Trace trace{19, 0};
        for (unsigned i = 0; i < 256; ++i) trace.mark(i, 1);
        double value = 0;
        trace.inspect(255, value);
        CHECK(value == 9.25);
    }
    sample = recorder.recent(19, 0);
    CHECK(recorder.takePause() && sample->breakValue == 9.25 && sample->steps[255].value == 1);
    CHECK(!sample->replaced(255) && !Trace::accepts(Output::Double, __builtin_nan("")));
    CHECK(!Trace::accepts(Output::Float, 1e200) && !Trace::accepts(Output::Integer, 2147483648.));
    CHECK(Trace::accepts(Output::Integer, -2147483648.) && !Trace::accepts(Output::ReadOnly, 5));
#if ALPHA_EDITOR_NODE_INSPECTOR
    checkWindow();
#endif
}
