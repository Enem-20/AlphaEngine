#include "ProfilerPanel.hpp"
#include <algorithm>
#include <cstdio>
#include <numeric>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef PSAPI_VERSION
#define PSAPI_VERSION 2
#endif
#include <windows.h>
#include <psapi.h>
#else
#include <sys/resource.h>
#endif

namespace Editor {
std::uint64_t ProfilerPanel::peakResidentBytes() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS counters{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters))) return counters.PeakWorkingSetSize;
#else
    rusage usage{};
    if (!getrusage(RUSAGE_SELF, &usage)) {
#ifdef __APPLE__
        return usage.ru_maxrss;
#else
        return std::uint64_t(usage.ru_maxrss) * 1024;
#endif
    }
#endif
    return 0;
}

void ProfilerPanel::chart(Surface& ui, Box box, const Profiler::History& history) const {
    ui.fill(box, Palette::field);
    const float target = view_ == View::Allocations ? 0.f : 1000.f / 60;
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

void ProfilerPanel::systems(Surface& ui, Box box) {
    if (box.h < 21) return;
    const auto& frame = profiler_.latest();
    const bool memory = view_ == View::Allocations;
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
    if (wide) ui.text({cols, y, 76, 20}, memory ? "Calls" : "p95 ms", Palette::secondary);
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
            else std::snprintf(label, sizeof(label), "%.3f", double(profiler_.systemHistory(index).p95()));
            ui.text({cols, y, 76, 20}, label, Palette::secondary);
        }
        std::snprintf(label, sizeof(label), "%.3f", memory ? value / 1024 : value);
        ui.text({right - 76, y, 76, 20}, label, Palette::heading);
    }
}

void ProfilerPanel::draw(Surface& ui, Box box) {
    if (box.w < 155 || box.h < 25) return;
    ui.fill(box, Palette::background);
    const int x = box.x + 4, width = box.w - 8, end = box.y + box.h;
    int y = box.y + 2;
    if (ui.button({x, y, 58, 21}, recording() ? "Pause" : "Record", recording())) profiler_.record(!recording());
    if (ui.button({x + 60, y, 44, 21}, "Clear", false, profiler_.history().count != 0)) {
        offset_ = 0;
        profiler_.clear();
    }
    int left = x + 114;
    if (width < 288 && box.h >= 48) {
        left = x;
        y += 23;
    }
    auto tab = [&](View mode, const char* title, int w) {
        if (left + w > x + width) return;
        const Box target{left, y, w, 21};
        if (ui.click(target)) {
            view_ = mode;
            offset_ = 0;
        }
        if (ui.hover(target)) ui.fill(target, Palette::hover);
        if (view_ == mode) ui.fill({left, y + 19, w, 2}, Palette::accent);
        ui.text(target, title, view_ == mode ? Palette::heading : Palette::secondary, true);
        left += w;
    };
    tab(View::CPU, "CPU", 38);
    tab(View::GPU, "GPU", 38);
    tab(View::Allocations, "Alloc", 48);
    tab(View::Sizes, "Sizes", 50);
    char label[128];
    const auto& frame = profiler_.latest();
    const bool showPeak = frame.peakResidentBytes && left + 158 <= x + width;
    if (showPeak) {
        std::snprintf(label, sizeof(label), "Peak RSS %.1f MiB", double(frame.peakResidentBytes) / 1048576);
        ui.text({x + width - 157, y, 154, 22}, label, Palette::secondary);
    }
    y += 24;
    auto line = [&](std::string_view text, unsigned color = Palette::heading) {
        if (y + 19 <= end) ui.text({x + 2, y, width - 4, 19}, text, color);
        y += 21;
    };
    if (!profiler_.history().count) {
        line(recording() ? "Recording..." : "Record frames. Run Play to inspect game systems.", Palette::muted);
        return;
    }
    const auto& gpu = profiler_.gpuHistory();
    const auto& cpu = profiler_.history();
    const auto& memory = profiler_.allocationHistory();
    const auto& series = view_ == View::GPU ? gpu : view_ == View::CPU ? cpu : memory;
    if (view_ == View::GPU) {
        if (profiler_.gpuUnavailable() || !gpu.count) {
            line(profiler_.gpuUnavailable() ? "GPU timers unavailable" : "Waiting for a GPU result from the main window", Palette::muted);
            return;
        }
        std::snprintf(label, sizeof(label), "GPU %.2f ms    p50 %.2f    p95 %.2f    p99 %.2f    %u samples",
                      gpu[gpu.count - 1], gpu.percentile(50), gpu.p95(), gpu.percentile(99), gpu.count);
        line(label);
        if (end - y >= 54) {
            unsigned late60{}, late120{};
            for (unsigned i = 0; i < gpu.count; ++i) {
                late60 += gpu[i] > 1000.f/60;
                late120 += gpu[i] > 1000.f/120;
            }
            std::snprintf(label,sizeof(label),"GPU over budget     60 Hz   %u / %u      120 Hz   %u / %u",
                          late60, gpu.count, late120, gpu.count);
            line(label, late60 ? Palette::warning : Palette::secondary);
        }
        line("Main window, delayed GPU results. Excludes swap and present.", Palette::muted);
        if (end - y >= 12) chart(ui, {x, y, width, end - y}, gpu);
        return;
    }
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
    systems(ui, {x, y, width, end - y});
}
}
