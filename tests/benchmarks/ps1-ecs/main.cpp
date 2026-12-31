// Standalone PS1 SDK consumer. Root counter 2 runs at CPU clock / 8.
#include "../../ArchetypeCheck.hpp"
#include <Alpha/Engine/FixedScene.hpp>
#include <Alpha/Engine/InlineJobs.hpp>
#include <hwregs_c.h>
#include <stdio.h>

namespace {
using namespace Alpha::Engine;
struct Point { int x, y; };
struct Delta { int dx, dy; };
constexpr unsigned capacity = 128, samples = 101, warmup = 8, steps = 8;

void update(Point& p, const Delta& v) {
    p.x += v.dx;
    p.y += v.dy;
}

struct Timings {
    unsigned short ticks[samples]{};
    void record(unsigned i, unsigned short value) {
        while (i && value < ticks[i - 1]) {
            ticks[i] = ticks[i - 1];
            --i;
        }
        ticks[i] = value;
    }
};

unsigned short measure(auto& scene) {
    const unsigned short start = TIMER_VALUE(2);
    for (unsigned i = 0; i < steps; ++i) {
        scene.template each<Point, Delta>(update);
        asm volatile("" ::: "memory");
    }
    return static_cast<unsigned short>(TIMER_VALUE(2) - start);
}

bool run(unsigned count, unsigned moving) {
    FixedScene<capacity, Point, Delta> fixed;
    Archetype<capacity, Point, Delta> active;
    Archetype<capacity, Point> idle;
    for (unsigned i = 0; i < count; ++i) {
        auto* object = fixed.createObject();
        Point p{int(i), 0};
        Delta v{2, -1};
        if (!object || !object->addComponent(p)) return false;
        if (i < moving) {
            if (!object->addComponent(v) || !active.insert(i, p, v)) return false;
        } else if (!idle.insert(i, p)) return false;
    }
    Timings a, b;
    for (unsigned i = 0; i < warmup + samples; ++i) {
        unsigned short first, second;
        if (i & 1) {
            second = measure(active);
            first = measure(fixed);
        } else {
            first = measure(fixed);
            second = measure(active);
        }
        if (i < warmup) continue;
        a.record(i - warmup, first);
        b.record(i - warmup, second);
    }
    for (unsigned i = 0; i < count; ++i) {
        const auto* p = fixed.objectAt(i)->getComponent<Point>();
        const auto* q = i < moving ? active.get<Point>(i) : idle.get<Point>(i);
        const int n = i < moving ? (samples + warmup) * steps : 0;
        if (!p || !q || p->x != q->x || p->y != q->y || p->x != int(i) + 2*n || p->y != -n) return false;
    }
    printf("ECS objects=%u moving=%u steps=%u fixed_p50=%u dense_p50=%u fixed_p95=%u dense_p95=%u\n",
           count, moving, steps, unsigned(a.ticks[samples/2]), unsigned(b.ticks[samples/2]),
           unsigned(a.ticks[95]), unsigned(b.ticks[95]));
    return a.ticks[samples/2] && b.ticks[samples/2];
}
}

int main() {
    Alpha::Engine::InlineJobs jobs;
    TIMER_CTRL(2) = 0x0200;
    const bool valid = test::checkArchetype(jobs) && run(42, 1) && run(128, 128);
    printf("ECS %s\n", valid ? "PASS" : "FAIL");
    for (;;) {}
}
