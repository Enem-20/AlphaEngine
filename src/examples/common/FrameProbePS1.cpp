#include <Alpha/Engine/detail/GameArenas.hpp>
#include <stdlib.h>
#include <stdio.h>
#include <hwregs_c.h>

extern "C" int __real_VSync(int);
extern "C" int __real_DrawSync(int);

namespace {
constexpr unsigned warm = 60, span = 1200;

struct Sample {
    unsigned short line, ticks;
    static Sample now() {
        return {static_cast<unsigned short>(TIMER_VALUE(1)), static_cast<unsigned short>(TIMER_VALUE(2))};
    }
    unsigned lines(Sample start) const { return static_cast<unsigned short>(line - start.line); }
    unsigned since(Sample start) const {
        unsigned elapsed = static_cast<unsigned short>(ticks - start.ticks);
        const auto estimate = lines(start) * 269u;
        while (elapsed + 32768u < estimate) elapsed += 65536u;
        return elapsed;
    }
};

struct Times {
    unsigned costs[span];
    unsigned summarize() {
        unsigned sum = 0;
        for (auto n : costs) sum += n;
        for (unsigned gap = span / 2; gap; gap /= 2) {
            for (unsigned i = gap; i < span; ++i) {
                const auto n = costs[i];
                unsigned j = i;
                while (j >= gap && costs[j-gap] > n) {
                    costs[j] = costs[j-gap];
                    j -= gap;
                }
                costs[j] = n;
            }
        }
        return sum;
    }
    static unsigned us(unsigned ticks) {
        return ticks / 2646 * 625 + (ticks % 2646 * 625 + 1323) / 2646;
    }
    void print(const char* name, unsigned sum) const {
        const auto avg = (sum + span / 2) / span;
        const auto p95 = costs[span * 95 / 100 - 1], peak = costs[span-1];
        printf("PROBE %s avg=%u p95=%u max=%u avg_us=%u p95_us=%u max_us=%u\n",
               name, avg, p95, peak, us(avg), us(p95), us(peak));
        printf("PROBE %s_ticks p50=%u p95=%u p99=%u\n", name, costs[span / 2 - 1], p95,
               costs[span * 99 / 100 - 1]);
    }
};

Times work, full;
Sample last, stop;
bool active, drew, waited;
unsigned frames, begin, lines, gpu, over, latestGpu, syncs, missing;
volatile unsigned probe;

void report(unsigned blanks) {
    auto& pool = Alpha::Engine::detail::gameArenas().pool;
    HeapUsage usage{};
    GetHeapUsage(&usage);
    const auto busy = work.summarize(), total = full.summarize();
    printf("PROBE frames=%u vblank=%u work=%u lines=%u gpu=%u full=%u over=%u vsync=%u missing=%u\n",
           span, blanks, busy, lines, gpu, total, over, syncs, missing);
    printf("PROBE pool=%u/%u peak=%u heap=%u stack=%u total=%u malloc=%u malloc_peak=%u\n",
           pool.used(), pool.capacity(), pool.peak(), usage.heap, usage.stack, usage.total, usage.alloc, usage.alloc_max);
    work.print("work", busy);
    full.print("full", total);
}
}

extern "C" void beginMeasure() {
    auto* mirror = reinterpret_cast<volatile unsigned*>((reinterpret_cast<unsigned>(&probe) & 0x1fffff) | 0xa0200000);
    probe = 0x1357acdf;
    const bool mirrored = *mirror == probe;
    probe = 0x34567890;
    printf("PROBE 2MB=%d START=%d\n", int(mirrored && *mirror == probe), __real_VSync(-1));
    TIMER_CTRL(2) = 0x0200;
    frames = lines = gpu = over = latestGpu = syncs = missing = 0;
    drew = waited = false;
    active = true;
}

extern "C" int __wrap_DrawSync(int mode) {
    if (!active || mode) return __real_DrawSync(mode);
    const auto start = Sample::now();
    const int result = __real_DrawSync(mode);
    const auto end = Sample::now();
    if (!waited) stop = end;
    latestGpu += end.since(start);
    drew = true;
    return result;
}

extern "C" int __wrap_VSync(int mode) {
    if (active && mode >= 0 && !waited) {
        stop = Sample::now();
        waited = true;
    }
    return __real_VSync(mode);
}

extern "C" void frameDone() {
    if (!active) return;
    const auto current = Sample::now();
    ++frames;
    if (frames == warm) begin = __real_VSync(-1);
    if (frames > warm) {
        const auto i = frames - warm - 1;
        const auto end = drew || waited ? stop : current;
        work.costs[i] = end.since(last);
        full.costs[i] = current.since(last);
        over += work.costs[i] > 65535;
        lines += end.lines(last);
        gpu += latestGpu;
        syncs += waited;
        missing += !drew;
        if (i + 1 == span) {
            active = false;
            report(static_cast<unsigned>(__real_VSync(-1)) - begin);
            return;
        }
    }
    last = current;
    latestGpu = 0;
    drew = waited = false;
}
