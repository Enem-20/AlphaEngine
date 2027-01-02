#include "ProfilerPanel.hpp"
#include "ProfileExport.hpp"
#include "ProfileComparison.hpp"
#include "ProfileBuildPanel.hpp"
#include "ProfileLive.hpp"
#include <algorithm>
#include <cstdio>
#include <numeric>
#include "BuildResults.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Engine/System.hpp>
#include "EditorProject.hpp"

namespace Editor {
ProfilerPanel::ProfilerPanel() = default;
void ProfilerPanel::pollLive() { live_->poll(); }
ProfilerPanel::~ProfilerPanel() {
#if ALPHA_PROFILE_ALLOCATIONS
    if (watching_) ProfileHeap::stop();
#endif
}

void ProfilerPanel::chart(Surface& ui, Box box, const Profiler::History& history) const {
    ui.fill(box, Palette::field);
    const float target = view_ == View::CPU || view_ == View::GPU ? 1000.f / 60 : 0.f;
    float high = std::max(1.f, target * 1.25f);
    for (unsigned i = 0; i < history.count; ++i) high = std::max(high, history[i]);
    const auto bars = std::min<unsigned>(history.count, std::min(60, box.w / 4));
    auto height = [&](float ms) { return std::clamp(int(ms * (box.h - 1) / high), 1, box.h - 1); };
    for (unsigned i = 0; i < bars; ++i) {
        float ms{};
        for (unsigned j = i * history.count / bars; j < (i + 1) * history.count / bars; ++j)
            ms = std::max(ms, history[j]);
        const int x = i * box.w / bars, right = (i + 1) * box.w / bars;
        int h = height(ms);
        ui.fill({box.x + x, box.y + box.h - h, right - x - 1, h}, target && ms > target ? Palette::warning : Palette::accent);
    }
    if (target) ui.fill({box.x, box.y + box.h - height(target), box.w, 1}, Palette::focus);
}

void ProfilerPanel::gpu(Surface& ui, Box box) {
    using Alpha::Engine::GpuPass;
    const auto& history = profiler_.gpuHistory();
    const bool detailed = profiler_.gpuHistory(GpuPass::Geometry).count != 0;
    const bool split = detailed && box.w >= 710;
    const int width = split ? box.w - std::clamp(box.w / 2, 310, 480) : box.w;
    int y = box.y;
    const int end = box.y + box.h;
    char label[128];
    auto line = [&](std::string_view text, unsigned color = Palette::heading) {
        if (y + 19 <= end) ui.text({box.x + 2, y, width - 4, 19}, text, color);
        y += 21;
    };
    if (profiler_.gpuUnavailable() || !history.count) {
        line(profiler_.gpuUnavailable() ? "GPU timers unavailable" : "Waiting for a GPU result from the main window", Palette::muted);
        return;
    }
    const float total = history[history.count - 1];
    std::snprintf(label, sizeof(label), "GPU %.2f ms    p50 %.2f    p95 %.2f    p99 %.2f    %u samples",
                  total, history.percentile(50), history.p95(), history.percentile(99), history.count);
    line(label);
    const int spare = split || !detailed ? 0 : 7 * 18;
    if (end - y >= spare + 21) {
        unsigned late60{}, late120{};
        for (unsigned i = 0; i < history.count; ++i) {
            late60 += history[i] > 1000.f/60;
            late120 += history[i] > 1000.f/120;
        }
        std::snprintf(label, sizeof(label), "Over budget     60 Hz   %u / %u      120 Hz   %u / %u",
                      late60, history.count, late120, history.count);
        line(label, late60 ? Palette::warning : Palette::secondary);
    }
    if (end - y >= spare + 21)
        line(detailed ? "Main window, delayed results. Excludes swap and present."
                      : "Only total GPU time is available for this sample.", Palette::muted);
    if (end - y >= spare + 16) {
        chart(ui, {box.x, y, width, end - y - spare - 3}, history);
        y = end - spare;
    }
    if (!detailed) return;
    const int x = split ? box.x + width + 8 : box.x;
    if (split) y = box.y;
    if (end - y < 36) return;
    const int right = box.x + box.w, w = right - x;
    const bool wide = w >= 265;
    const int name = w - (wide ? 138 : 70);
    static constexpr std::string_view names[]{
        "Setup / uploads", "Shadows", "Geometry", "Lit geometry + lighting", "Post-processing", "UI"
    };
    static_assert(std::size(names) == static_cast<unsigned>(GpuPass::Count));
    const int rows = (end - y) / 18 - 1;
    const int last = std::max(0, int(std::size(names)) - rows);
    offset_ = std::clamp(offset_ + ui.scroll(box), 0, last);
    ui.fill({x, y, w, 18}, Palette::section);
    ui.text({x + 4, y, name - 4, 18}, last ? "Pass (scroll)" : "Pass", Palette::secondary);
    if (wide) ui.text({right - 134, y, 66, 18}, "p95 ms", Palette::secondary);
    ui.text({right - 66, y, 66, 18}, "Last ms", Palette::secondary);
    for (int i = offset_; i < int(std::size(names)) && i < offset_ + rows; ++i) {
        y += 18;
        const auto& times = profiler_.gpuHistory(static_cast<GpuPass>(i));
        const float value = times[times.count - 1];
        if ((i - offset_) % 2 == 0) ui.fill({x, y, w, 18}, Palette::surface);
        if (total > 0 && value > 0) ui.fill({x, y, int(name * value / total), 18}, Palette::selection);
        ui.text({x + 4, y, name - 4, 18}, names[i]);
        if (wide) {
            std::snprintf(label, sizeof(label), "%.3f", times.p95());
            ui.text({right - 134, y, 66, 18}, label, Palette::secondary);
        }
        std::snprintf(label, sizeof(label), "%.3f", value);
        ui.text({right - 66, y, 66, 18}, label, Palette::heading);
    }
}

void ProfilerPanel::memory(Surface& ui, Box box) {
    const auto& data = profiler_.memory();
    const auto& gpu = data.graphics;
    auto mib = [](std::uint64_t bytes) { return double(bytes) / 1048576.; };
    const bool split = box.w >= 650;
    const int width = split ? (box.w - 10) / 2 : box.w;
    const int middle = box.y + box.h / 2;
    const int end = box.y + box.h;
    auto section = [&](int left, int y, int bottom, bool video) {
        auto line = [&](unsigned tone, const char* format, auto... values) {
            char text[128];
            std::snprintf(text, sizeof(text), format, values...);
            if (y + 18 <= bottom) ui.text({left, y, width, 18}, text, tone);
            y += 19;
        };
        const auto& series = video ? data.graphicsMiB : data.residentMiB;
        if (!video) {
            if (data.process.resident)
                line(Palette::heading, "RAM  %.2f MiB    Process RSS", mib(data.process.resident));
            else line(Palette::muted, "Process RSS unavailable");
            if (data.process.peak && y + 18 <= bottom)
                line(Palette::secondary, "Peak RSS  %.2f MiB", mib(data.process.peak));
            if (bottom - y >= 48) line(Palette::muted, "Editor + Play, excluding child processes");
        } else {
            if (!data.hasGraphics) {
                line(Palette::muted, "Waiting for renderer memory data");
                return;
            }
            if (gpu.budget) {
                line(gpu.usage > gpu.budget ? Palette::warning : Palette::heading,
                     "VRAM  %.2f MiB    Driver estimate", mib(gpu.usage));
                line(Palette::secondary, "Budget %.1f MiB    Heap %.1f MiB", mib(gpu.budget), mib(gpu.capacity));
                if (bottom - y >= 10) {
                    ui.fill({left, y, width, 5}, Palette::field);
                    const int used = int(width * std::min(1., double(gpu.usage) / gpu.budget));
                    if (used) ui.fill({left, y, used, 5}, used == width ? Palette::warning : Palette::focus);
                    y += 9;
                }
            } else line(Palette::heading, "VRAM  %.2f MiB    Tracked only", mib(gpu.tracked()));
            if (bottom - y >= 38) {
                line(Palette::secondary, "Textures %.2f MiB    Cached %.2f MiB", mib(gpu.textures), mib(gpu.cachedTextures));
                line(Palette::secondary, "Meshes %.2f MiB    Targets %.2f MiB", mib(gpu.meshes), mib(gpu.targets));
                if (gpu.poolBlocks && bottom - y >= 19)
                    line(Palette::secondary, "Pools %u   %.2f MiB   Free %.2f   Split %.2f", gpu.poolBlocks,
                         mib(gpu.poolReserved), mib(gpu.poolFree), mib(gpu.poolFragmented));
                if (gpu.streamingBudget && bottom - y >= 19)
                    line(Palette::secondary, "Mips %.2f / %.2f MiB   Upload %.2f   Reduced %u",
                         mib(gpu.streamedTextures), mib(gpu.streamingBudget), mib(gpu.streamedUploads), gpu.reducedTextures);
            }
        }
        if (series.count && bottom - y >= 14) chart(ui, {left, y + 2, width, bottom - y - 2}, series);
    };
    section(box.x, box.y, split ? end : middle - 2, false);
    section(split ? box.x + width + 10 : box.x, split ? box.y : middle + 2, end, true);
}

void ProfilerPanel::applyLink(Alpha::Engine::Runtime& runtime) const {
    runtime.networkSimulation = link_;
}

// The controls also work before Play and while recording is paused.
static Box simulateLink(Surface& ui, Box box, Alpha::Engine::Net::Simulation& link) {
    using Simulation = Alpha::Engine::Net::Simulation;
    struct Preset { const char* title; Simulation values; };
    constexpr Preset presets[]{{"Off",{}},{"Wi-Fi",{30,10,1}},{"Mobile",{90,35,3}},{"Poor",{180,80,10}}};
    const bool wide=box.w>=740;
    const int width=wide ? 256 : box.w;
    if (box.h<22) return {};
    for (int i=0;i<4;++i) {
        const auto& [name,p]=presets[i];
        const bool selected=p.lagMs==link.lagMs && p.jitterMs==link.jitterMs && p.lossPercent==link.lossPercent;
        if (ui.button({box.x+i*width/4,box.y,width/4-2,21},name,selected)) link=p;
    }
    const int columns=box.w>=465 ? 3 : 1;
    const int start=wide ? width+4 : 0;
    const int cell=(box.w-start)/columns;
    int top=box.y+(wide ? 0 : 24);
    const int bottom=box.y+box.h;
    auto adjust=[&](int index,const char* name,unsigned& value,unsigned step,unsigned limit,const char* unit) {
        const int x=box.x+start+index%columns*cell;
        const int y=top+index/columns*23;
        if (y+21>bottom) return;
        if (ui.button({x,y,22,21},"-",false,value>0)) value-=std::min(value,step);
        if (ui.button({x+cell-25,y,22,21},"+",false,value<limit)) value=std::min(value+step,limit);
        char text[40];
        std::snprintf(text,sizeof(text),"%s %u%s",name,value,unit);
        ui.text({x+22,y,cell-47,21},text,Palette::text,true);
    };
    adjust(0,"Lag",link.lagMs,10,1000,"ms");
    adjust(1,"Jitter",link.jitterMs,5,1000,"ms");
    adjust(2,"Loss",link.lossPercent,1,100,"%");
    top+=3/columns*23+2;
    return {box.x,top,box.w,std::max(0,bottom-top)};
}

static std::filesystem::path multiplayerExecutable() {
    auto base = Alpha::Engine::executableDirectory(nullptr);
    if (!base) return {};
    auto file = *base / "AlphaServer";
#if defined(_WIN32)
    file += ".exe";
#endif
    return file;
}

void ProfilerPanel::network(Surface& ui, Box box) {
    using Mode = NetworkLaunch::Mode;
    using Devices = NetworkLaunch::Devices;
    static constexpr std::string_view modes[]{"Project", "Peer", "Local", "Sample"};
    static constexpr std::string_view devices[]{"Keyboard + pad", "Two pads", "Split keyboard"};
    const bool local = mode_ == Mode::Local;
    const bool pair = local || mode_ == Mode::Peer;
    if (!local) box=simulateLink(ui,box,link_);
    if (box.h<22 || box.w<246) return;
    NetworkLaunch::State remote;
    if (launch_.started()) launch_.poll(remote);
    const bool idle = !remote.running;
    int x = box.x;
    auto button = [&](int width, std::string_view title, bool enabled, bool active=false) {
        const Box area{x,box.y,width-2,21};
        x += width;
        return ui.button(area, title, active, enabled);
    };
    if (button(66, modes[unsigned(mode_)], idle, true)) {
        mode_ = Mode((unsigned(mode_) + 1) % std::size(modes));
        launch_.stop();
        offset_ = 0;
        return;
    }
    if (local) {
        if (button(124, devices[unsigned(devices_)], idle))
            devices_ = Devices((unsigned(devices_) + 1) % std::size(devices));
    } else {
        if (pair) {
            ui.text({x, box.y, 62, 21}, "2 total", Palette::heading, true);
            x += 62;
        } else {
            if (button(22,"-",idle && clients_>1)) --clients_;
            ui.text({x,box.y,18,21},std::to_string(clients_),Palette::heading,true);
            x+=18;
            if (button(22,"+",idle && clients_<8)) ++clients_;
        }
        if (button(62,bots_?"Bots":"Players",idle,bots_)) bots_=!bots_;
    }
    if (button(56,idle?"Run":"Stop",true,!idle)) {
        if (!idle) launch_.stop();
        else if (mode_ == Mode::Sample) launch_.start(multiplayerExecutable(), clients_, bots_, link_, true);
        else launch_.startProject(multiplayerExecutable(), project.root, project.bin / project.library, scene_,
                                  pair ? 2 : clients_, !local && bots_, link_, mode_, devices_);
        offset_=0;
        return;
    }
    if (box.w<510) {
        box.y+=24;
        box.h-=24;
        x=box.x;
    }
    const bool savedOnly = idle && unsaved_ && mode_ != Mode::Sample;
    const auto hint = mode_ == Mode::Sample ? "Arena demo" : savedOnly ? "Run uses the last saved scene" :
                      mode_ == Mode::Peer ? "Host + one client" :
                      local ? "Two players in one window" : "Server + clients";
    if (box.h>=21) ui.text({x+2,box.y,box.x+box.w-x-2,21},
        remote.message.empty() ? hint : std::string_view(remote.message),
        idle && (savedOnly || !remote.message.empty()) ? Palette::warning : Palette::muted);
    box.y+=24;
    box.h-=24;
    if (box.h<20) return;
    if (local) {
        ui.text({box.x + 2, box.y, box.w - 4, 19}, "Player 1 / Player 2", Palette::heading);
        if (box.h >= 40)
            ui.text({box.x + 2, box.y + 20, box.w - 4, 19},
                    devices_ == Devices::KeyboardPad ? "Keyboard / Gamepad" :
                    devices_ == Devices::Pads ? "Gamepad 1 / Gamepad 2" : "Shared keyboard", Palette::text);
        return;
    }
    const auto& profile = idle ? profiler_.network() : remote.profile;
    if (!profile.active()) {
        ui.text({box.x + 2, box.y, box.w - 4, 19}, !idle ? "Waiting for server data" :
            recording() ? "Waiting for session in Play" : "Play + Record for network stats", Palette::muted);
        return;
    }
    const auto& m = profile.latest();
    const auto& latency = profiler_.latencyHistory();
    const bool split = idle && box.w >= 560 && latency.count;
    const int width = split ? 316 : box.w;
    const int rows = std::max(0, box.h / 20);
    const auto traffic = profile.traffic.entries();
    const int lines = 14 + int(traffic.size()) + !traffic.empty();
    offset_ = std::clamp(offset_ + ui.scroll(box), 0, std::max(0, lines - rows));
    int row = -offset_;
    auto line = [&](unsigned color, const char* format, auto... args) {
        const int i = row++;
        if (i < 0 || i >= rows) return;
        char text[96];
        std::snprintf(text, sizeof(text), format, args...);
        ui.text({box.x + 2, box.y + i * 20, width - 4, 19}, text, color);
    };
    line(Palette::heading, "Peers %u   Pending %u", m.peers, m.pending);
    if (!traffic.empty()) line(Palette::heading, "Component    Out / In (KiB)");
    for (const auto& item : traffic)
        line(Palette::text, "%s   %.2f / %.2f", item.name, item.sentBytes/1024., item.receivedBytes/1024.);
    if (!idle && m.rttSamples) line(Palette::heading, "RTT %.1f ms", m.rttMs);
    else if (idle && latency.count) line(Palette::heading, "RTT %.1f ms   P95 %.1f ms", m.rttMs, latency.p95());
    else line(Palette::muted, "No RTT samples");
    line(Palette::text, "Simulated drops %u   Delayed %u", m.simulatedDrops, m.delayed);
    line(Palette::text, "Full %u   Delta %u", m.fullUpdates, m.deltaUpdates);
    line(Palette::text, "Fragments   %u out   %u in", m.fragmentsSent, m.fragmentsReceived);
    line(Palette::text, "Reliable   %u / %u    Retries %u", m.reliableSent, m.reliableReceived, m.retries);
    line(Palette::text, "Objects %u   Resyncs %u", m.worldObjects, m.resyncs);
    line(Palette::text, "Out %.2f KiB/s   In %.2f KiB/s", profile.perSecond.sentKiB, profile.perSecond.receivedKiB);
    line(Palette::secondary, "Sent %u   %.1f KiB", m.sentPackets, m.sentBytes / 1024.);
    line(Palette::secondary, "Received %u   %.1f KiB", m.receivedPackets, m.receivedBytes / 1024.);
    line(Palette::text, "Skipped snapshots %u", m.gaps);
    line(Palette::text, "Stale %u   Rejected %u", m.stale, m.rejected);
    line(Palette::text, "Corrections %u   Replay %u", m.corrections, m.replayed);
    line(Palette::text, "Reconnects %u", m.reconnects);
    if (idle && latency.count) {
        const int left = split ? width + 6 : 0, top = split ? 0 : lines * 20;
        if (box.h - top >= 16) chart(ui, {box.x + left, box.y + top, box.w - left, box.h - top}, latency);
    }
}

void ProfilerPanel::systems(Surface& ui, Box box, const Profiler::Snapshot& frame) {
    if (box.h < 21) return;
    const bool memory = view_ == View::Allocations;
    const bool historical = view_ == View::Timeline;
    const bool wide = box.w >= 286;
    const int phase = box.w >= 405 ? 106 : 0;
    const int metrics = wide ? 154 : 76;
    const int x = box.x, right = x + box.w, cols = right - metrics;
    const int name = x + phase + 4, width = cols - name - 3;
    int y = box.y;
    ui.fill({x, y, box.w, 20}, Palette::section);
    if (phase) ui.text({x + 4, y, phase - 6, 20}, "Phase", Palette::secondary);
    char label[96];
    std::snprintf(label, sizeof(label), frame.dropped ? "System (+%u omitted)" : "System", frame.dropped);
    ui.text({name, y, width, 20}, label, Palette::secondary);
    if (wide) ui.text({cols, y, 76, 20}, memory ? "Calls" : historical ? "Frame %" : "p95 ms", Palette::secondary);
    const Box sort{right - 76, y, 76, 20};
    if (ui.click(sort)) {
        hottest_ = !hottest_;
        offset_ = 0;
    }
    if (ui.hover(sort)) ui.fill(sort, Palette::hover);
    ui.text(sort, memory ? (hottest_ ? "Self KiB v" : "Self KiB") : (hottest_ ? "Self ms v" : "Self ms"),
            hottest_ ? Palette::heading : Palette::secondary);
    y += 21;
    std::array<unsigned, Profiler::limit> order;
    std::iota(order.begin(), order.begin() + frame.count, 0u);
    if (hottest_) {
        std::sort(order.begin(), order.begin() + frame.count, [&](unsigned a, unsigned b) {
            const auto& lhs = frame.entries[a];
            const auto& rhs = frame.entries[b];
            if (memory && lhs.allocations.bytes != rhs.allocations.bytes)
                return lhs.allocations.bytes > rhs.allocations.bytes;
            return lhs.ms != rhs.ms ? lhs.ms > rhs.ms : a < b;
        });
    }
    const int rows = std::min(40, (box.h - 21) / 20);
    offset_ = std::clamp(offset_ + ui.scroll(box), 0, std::max(0, int(frame.count) - rows));
    for (int i = offset_; i < int(frame.count) && i < offset_ + rows; ++i, y += 20) {
        const auto index = order[i];
        const auto& item = frame.entries[index];
        if ((i - offset_) % 2 == 0) ui.fill({x, y, box.w, 20}, Palette::surface);
        if (phase) ui.text({x + 4, y, phase - 6, 20}, item.phase, Palette::muted);
        const double total = memory ? double(frame.allocations.bytes) : frame.ms;
        const double value = memory ? double(item.allocations.bytes) : item.ms;
        const int bar = total > 0 ? int(std::min(1., value / total) * width) : 0;
        if (bar) ui.fill({name, y + 1, bar, 18}, Palette::selection);
        ui.text({name, y, width, 20}, item.name);
        if (wide) {
            if (memory) std::snprintf(label, sizeof(label), "%llu", static_cast<unsigned long long>(item.allocations.calls));
            else if (historical) std::snprintf(label, sizeof(label), "%.1f%%", total > 0 ? value * 100 / total : 0.);
            else std::snprintf(label, sizeof(label), "%.3f", double(profiler_.systemHistory(index).p95()));
            ui.text({cols, y, 76, 20}, label, Palette::secondary);
        }
        std::snprintf(label, sizeof(label), "%.3f", memory ? value / 1024 : value);
        ui.text({right - 76, y, 76, 20}, label, Palette::heading);
    }
}

void ProfilerPanel::exportTimeline() {
    // Explicit export freezes the recording before doing any I/O.
    profiler_.record(false);
    timeline_.arm(false);
    exportFailed_ = true;
    const auto directory = project.build / "profiles";
    std::error_code ec;
    if (!project.build.empty()) std::filesystem::create_directories(directory, ec);
    if (project.build.empty() || ec || std::filesystem::is_symlink(directory, ec) || ec) {
        notice_ = "Cannot create profiles in project build directory";
        return;
    }
    using namespace std::chrono;
    const auto stamp = duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
    const auto name = std::to_string(stamp) + ".json";
    if (auto status = ProfileExport::save(directory / name, timeline_, profiler_, "editor+play", scene_); !status) {
        notice_ = status.error();
        return;
    }
    notice_ = "Saved profiles/" + name;
    exportFailed_ = false;
}

void ProfilerPanel::timeline(Surface& ui, Box box) {
    if (box.h < 21) return;
    int x = box.x, y = box.y;
    const int end = box.y + box.h;
    auto button = [&](int width, std::string_view title, bool active = false, bool enabled = true) {
        const Box target{x, y, width - 2, 21};
        x += width;
        return y + 21 <= end && ui.button(target, title, active, enabled);
    };
    auto inspect = [&](unsigned index) {
        profiler_.record(false);
        timeline_.select(index);
        notice_.clear();
        offset_ = 0;
    };
    char label[144];
    const auto count = timeline_.count();
    std::snprintf(label, sizeof(label), "%u Hz", timeline_.hz());
    if (button(54, label)) {
        timeline_.cycleBudget();
        notice_.clear();
    }
    if (button(45, "Trap", timeline_.armed())) {
        timeline_.arm(!timeline_.armed());
        if (timeline_.armed()) profiler_.record(true);
        notice_.clear();
    }
    if (button(46, "Peak", false, count > 0)) inspect(timeline_.peak());
    if (box.w < 245) {
        x = box.x;
        y += 23;
    }
    if (button(26, "<", false, timeline_.selected() > 0)) inspect(timeline_.selected() - 1);
    if (button(26, ">", false, timeline_.selected() + 1 < count)) inspect(timeline_.selected() + 1);
    if (button(48, "JSON", false, count > 0)) exportTimeline();
    if (box.x + box.w - x < 300) {
        x = box.x;
        y += 23;
    } else x += 5;
    if (y + 19 > end) return;
    const Box status{x, y, box.x + box.w - x, 20};
    if (!count) {
        ui.text(status, timeline_.armed() ? "Waiting for a late frame" : "Record or Trap a late CPU frame", Palette::muted);
        return;
    }
    const auto& times = profiler_.history();
    const auto late = timeline_.late();
    if (!notice_.empty()) ui.text(status, notice_, exportFailed_ ? Palette::warning : Palette::success);
    else {
        std::snprintf(label, sizeof(label), "Late %u/%u   p95 %.2f   p99 %.2f ms",
                      late, count, times.p95(), times.percentile(99));
        ui.text(status, label, late ? Palette::warning : Palette::secondary);
    }
    y += 23;
    if (end - y >= 86) {
        const Box plot{box.x, y, box.w, std::clamp((end - y) / 4, 22, 60)};
        ui.fill(plot, Palette::field);
        const float target = timeline_.budget();
        const float high = std::max(target * 1.25f, times[timeline_.peak()]);
        // Even the minimum panel width is wider than the 120-frame ring.
        for (unsigned i = 0; i < count; ++i) {
            const int left = i * plot.w / count, right = (i + 1) * plot.w / count;
            const Box column{plot.x + left, y, right - left, plot.h};
            if (ui.click(column)) inspect(i);
            const int height = std::max(1, int(times[i] * (plot.h - 1) / high));
            ui.fill({column.x, y + plot.h - height, std::max(1, column.w - 1), height},
                    times[i] > target ? Palette::warning : Palette::accent);
            if (ui.hover(column)) ui.outline(column, Palette::secondary);
        }
        ui.fill({plot.x, y + plot.h - int(target * (plot.h - 1) / high), plot.w, 1}, Palette::secondary);
        const auto selected = timeline_.selected();
        const int left = selected * plot.w / count;
        ui.outline({plot.x + left, y, int((selected + 1) * plot.w / count) - left, plot.h}, Palette::focus);
        y += plot.h + 2;
    }
    if (y + 19 > end) return;
    const auto& frame = timeline_[timeline_.selected()];
    const auto number = static_cast<unsigned long long>(timeline_.number(timeline_.selected()));
    std::snprintf(label, sizeof(label), "#%llu   CPU %.2f / %.2f ms", number, frame.ms, timeline_.budget());
    ui.text({box.x, y, box.w, 19}, label, frame.ms > timeline_.budget() ? Palette::warning : Palette::heading);
#if ALPHA_PROFILE_ALLOCATIONS
    if (box.w > 430) {
        std::snprintf(label, sizeof(label), "%llu calls   %.2f KiB", static_cast<unsigned long long>(frame.allocations.calls),
                      frame.allocations.bytes / 1024.);
        ui.text({box.x + 250, y, box.w - 250, 19}, label, Palette::secondary);
    }
#endif
    y += 20;
    systems(ui, {box.x, y, box.w, end - y}, frame);
}

void ProfilerPanel::draw(Surface& ui, Box box, Alpha::Engine::Window* window) {
    if (box.w < 155 || box.h < 25) return;
    observe();
    ui.fill(box, Palette::background);
    const int x = box.x + 4, width = box.w - 8, end = box.y + box.h;
    int y = box.y + 2;
    if (ui.button({x, y, 58, 21}, recording() ? "Pause" : "Record", recording())) {
        profiler_.record(!recording());
        timeline_.arm(false);
        notice_.clear();
    }
    if (ui.button({x + 60, y, 44, 21}, "Clear", false, profiler_.history().count != 0)) {
        offset_ = 0;
        profiler_.clear();
        timeline_.clear();
        notice_.clear();
        world_.clear();
    }
    int left = x + 114;
    if (width < 404 && box.h >= 48) {
        left = x;
        y += 23;
    }
    auto tab = [&](View mode, int w) {
        if (left + w > x + width && y + 45 <= end) {
            y += 23;
            left = x;
        }
        if (left + w > x + width) return;
        const Box target{left, y, w, 21};
        if (ui.click(target)) {
            view_ = mode;
            offset_ = 0;
        }
        if (ui.hover(target)) ui.fill(target, Palette::hover);
        if (view_ == mode) ui.fill({left, y + 19, w, 2}, Palette::accent);
        ui.text(target, labels[static_cast<unsigned>(mode)], view_ == mode ? Palette::heading : Palette::secondary, true);
        left += w;
    };
    tab(View::CPU, 38);
    tab(View::GPU, 38);
    tab(View::Allocations, 48);
    tab(View::Sizes, 50);
    tab(View::Memory, 66);
    tab(View::Builds, 50);
    tab(View::World, 56);
    tab(View::Network, 72);
    tab(View::Timeline, 70);
    tab(View::Compare, 72);
    tab(View::Live, 36);
    char label[128];
    const auto& frame = profiler_.latest();
    const bool showPeak = frame.peakResidentBytes && left + 158 <= x + width;
    if (showPeak) {
        std::snprintf(label, sizeof(label), "Peak RSS %.1f MiB", double(frame.peakResidentBytes) / 1048576);
        ui.text({x + width - 157, y, 154, 22}, label, Palette::secondary);
    }
    y += 24;
    if (view_ == View::World) {
        world_.draw(ui, {x, y, width, end - y}, recording());
        return;
    }
    auto line = [&](std::string_view text, unsigned color = Palette::heading) {
        if (y + 19 <= end) ui.text({x + 2, y, width - 4, 19}, text, color);
        y += 21;
    };
    if (view_ == View::Builds) {
        if (!buildTimings_) buildTimings_ = std::make_unique<ProfileBuildPanel>();
        if (buildTimings_->draw(ui, {x, y, width, end - y}, project.build)) return;
        y += 24;
        if (targets_.empty()) line("Build a memory-limited target to see its link report.", Palette::muted);
        else if (end - y < 146 || width < 240) {
            const auto& item = targets_.front();
            line(item.label);
            line(item.memory->summary());
            line(item.memory->budget(), Palette::secondary);
        } else BuildResults::draw(ui, {x, y, width, end - y}, targets_, offset_);
        return;
    }
    if (view_ == View::Network) {
        network(ui, {x, y, width, end - y});
        return;
    }
    if (view_ == View::Timeline) {
        timeline(ui, {x, y, width, end - y});
        return;
    }
    if (view_ == View::Live) {
        if (!live_) live_ = std::make_unique<ProfileLive>();
        live_->draw(ui, {x, y, width, end - y}, project.build);
        return;
    }
    if (view_ == View::Compare) {
        if (!comparison_) comparison_ = std::make_unique<ProfileComparison>();
        comparison_->draw(ui, {x, y, width, end - y}, project.build, timeline_, profiler_, scene_, window);
        return;
    }
    if (view_ == View::Memory) {
#if ALPHA_PROFILE_ALLOCATIONS
        if (end - y >= 21) {
            if (ui.button({x, y, 92, 21}, watching_ ? "End watch" : "Watch new", watching_)) {
                if (watching_) {
                    ProfileHeap::stop();
                    growth_.reset();
                    watching_ = false;
                } else {
                    watching_ = ProfileHeap::start();
                    watchFailed_ = !watching_;
                }
            }
            const char* hint = watchFailed_ ? "Cannot allocate watch table" : "Track editor zones during Record";
            auto tone = watchFailed_ ? Palette::warning : Palette::muted;
            if (watching_) {
                const auto held = ProfileHeap::totals();
                std::snprintf(label, sizeof(label), "%.2f KiB held   %llu requests   %llu omitted",
                    double(held.bytes) / 1024., static_cast<unsigned long long>(held.calls),
                    static_cast<unsigned long long>(held.omitted));
                hint = label;
                tone = held.omitted ? Palette::warning : Palette::heading;
            }
            ui.text({x + 98, y, width - 98, 21}, hint, tone);
            y += 23;
        }
        if (watching_ && end - y >= 22 && width >= 204) {
            if (ui.button({x,y,108,21}, growth_ ? "Checkpoint" : "Baseline")) {
                if (!growth_) growth_ = std::make_unique<ProfileGrowth>();
                growth_->mark(ProfileHeap::snapshot());
                offset_ = 0;
            }
            if (growth_ && ui.button({x+110,y,90,21}, "Close list")) growth_.reset();
            y += 23;
            if (growth_) {
                if (growth_->samples() == 1) line("Repeat the action, then take a checkpoint.",Palette::muted);
                else if (growth_->rows.empty()) line("No retained growth since baseline.",Palette::success);
                else line("Consecutive increases    Delta    Owner",Palette::secondary);
                const auto count = std::max(0,(end-y)/21);
                const int total = int(growth_->rows.size());
                offset_ = std::clamp(offset_ + ui.scroll(box),0,std::max(0,total-count));
                for (int i = offset_; i < std::min(total,offset_+count); ++i) {
                    const auto& row = growth_->rows[i];
                    std::snprintf(label,sizeof(label),"%u x    +%.2f KiB    %s / %s",row.streak,
                        row.growth/1024.,row.owner.zone.phase,row.owner.zone.name);
                    line(label,row.streak >= 3 ? Palette::warning : Palette::text);
                }
                return;
            }
        }
#endif
        memory(ui, {x, y, width, end - y});
        return;
    }
    if (!profiler_.history().count) {
        line(recording() ? "Recording..." : "Record frames. Run Play to inspect game systems.", Palette::muted);
        return;
    }
    if (view_ == View::GPU) {
        gpu(ui, {x, y, width, end - y});
        return;
    }
    const auto& gpu = profiler_.gpuHistory();
    const auto& cpu = profiler_.history();
    const auto& memory = profiler_.allocationHistory();
    const auto& series = view_ == View::CPU ? cpu : memory;
    if (view_ == View::Sizes) {
#if ALPHA_PROFILE_ALLOCATIONS
        std::snprintf(label, sizeof(label), "Frame thread     %llu requests    %.2f KiB    Largest %.2f KiB",
                      static_cast<unsigned long long>(frame.allocations.calls), double(frame.allocations.bytes)/1024,
                      double(frame.largest)/1024);
        line(label);
        constexpr const char* ranges[]{"0 - 64 B", "65 - 256 B", "257 B - 1 KiB", "1 - 4 KiB", "4 - 64 KiB", "> 64 KiB"};
        static_assert(std::size(ranges) == std::tuple_size_v<decltype(frame.sizes)>);
        const int rows = std::max(0, (end-y)/22);
        offset_ = std::clamp(offset_ - ui.scroll(box), 0, std::max(0, int(frame.sizes.size())-rows));
        for (int i=offset_; i<int(frame.sizes.size()) && i<offset_+rows; ++i) {
            const auto entry=frame.sizes[i];
            const double share=double(entry.bytes)/std::max(1.,double(frame.allocations.bytes));
            ui.fill({x,y,int(width*share),20}, Palette::selection);
            ui.text({x+4,y,113,20},ranges[i]);
            std::snprintf(label,sizeof(label),"%llu calls     %.2f KiB     %.1f%%",
                          static_cast<unsigned long long>(entry.calls),double(entry.bytes)/1024,share*100);
            ui.text({x+122,y,width-126,20},label);
            y+=22;
        }
#else
        line("Allocation tracking unavailable on this build", Palette::muted);
#endif
        return;
    }
    if (view_ == View::Allocations) {
#if ALPHA_PROFILE_ALLOCATIONS
        std::snprintf(label, sizeof(label), "%llu calls    %.2f KiB    p95 %.2f KiB",
                      static_cast<unsigned long long>(frame.allocations.calls), memory[memory.count - 1], memory.p95());
        line(label);
        line("Editor + Play, frame thread, C++ new/new[] requests", Palette::muted);
        if (frame.peakResidentBytes && !showPeak && end - y >= 63) {
            std::snprintf(label, sizeof(label), "Peak RSS %.1f MiB", double(frame.peakResidentBytes) / 1048576);
            line(label, Palette::secondary);
        }
#else
        line("Allocation tracking unavailable on this build", Palette::muted);
        return;
#endif
    } else {
        if (width >= 485 && gpu.count && !profiler_.gpuUnavailable())
            std::snprintf(label, sizeof(label), "CPU %.2f ms    p95 %.2f ms    %u frames    GPU %.2f ms (async)",
                          frame.ms, cpu.p95(), cpu.count, gpu[gpu.count - 1]);
        else std::snprintf(label, sizeof(label), "CPU %.2f ms    p95 %.2f ms    %u frames", frame.ms, cpu.p95(), cpu.count);
        line(label);
    }
    if (end - y >= 118) {
        const int height = std::min(54, (end - y) / 4);
        chart(ui, {x, y, width, height}, series);
        y += height + 5;
    }
    systems(ui, {x, y, width, end - y}, frame);
}
}
