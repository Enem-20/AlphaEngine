// Compare the existing typed scene and explicit archetypes on identical data.
#include <Alpha/Engine/Archetype.hpp>
#include <Alpha/Engine/FixedScene.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <memory>
#include <utility>

namespace {
using namespace Alpha::Engine;
using Clock = std::chrono::steady_clock;
constexpr unsigned count = 32768, warmup = 40, frames = 301;
struct Position { float x, y; };
struct Velocity { float dx, dy; };

Position initial(unsigned i) { return {float(i % 1024), float(i / 1024)}; }
Velocity velocity(unsigned i) { return {.25f * (1 + i % 4), -.125f * (1 + i % 7)}; }
void move(Position& p, const Velocity& v) {
    p.x += v.dx;
    p.y += v.dy;
}

template<unsigned N> struct TypedSceneBench {
    FixedScene<N, Position, Velocity> scene;
    bool add(unsigned i, bool moving) {
        auto* obj = scene.createObject();
        return obj && obj->addComponent(initial(i)) && (!moving || obj->addComponent(velocity(i)));
    }
    bool toggle(unsigned i) {
        auto* obj = scene.objectAt(i);
        if (obj->template getComponent<Velocity>()) return obj->template removeComponent<Velocity>();
        return obj->addComponent(velocity(i));
    }
    void step() { scene.template each<Position, Velocity>(move); }
    const auto* position(unsigned i) { return scene.objectAt(i)->template getComponent<Position>(); }
    const auto* speed(unsigned i) { return scene.objectAt(i)->template getComponent<Velocity>(); }
};

template<unsigned N> struct TableBench {
    Archetype<N, Position, Velocity> moving;
    Archetype<N, Position> parked;
    bool add(unsigned i, bool active) {
        return active ? moving.insert(i, initial(i), velocity(i)) : parked.insert(i, initial(i));
    }
    bool toggle(unsigned i) {
        if (moving.contains(i)) return moving.moveTo(i, parked);
        return parked.moveTo(i, moving, velocity(i));
    }
    void step() { moving.template each<Position, Velocity>(move); }
    const auto* position(unsigned i) {
        if (moving.contains(i) == parked.contains(i)) return static_cast<const Position*>(nullptr);
        return moving.contains(i) ? moving.template get<Position>(i) : parked.template get<Position>(i);
    }
    const auto* speed(unsigned i) { return moving.template get<Velocity>(i); }
};
using Fixed = TypedSceneBench<count>;
using Tables = TableBench<count>;
using Moving = decltype(Tables::moving);

struct Samples {
    std::array<double, 2 * frames> times{};
    unsigned used{};
    double median() const { return .5 * (times[frames - 1] + times[frames]); }
    double p95() const { return times[(times.size() * 95 - 1) / 100]; }
};

// Model the cardinality of a small scene. Only the arithmetic kernel is
// measured. Batch steps to keep clock overhead below a nanosecond per step.
template<class Storage>
bool small(Samples& samples, unsigned objects, unsigned movers) {
    constexpr unsigned batch = 512;
    auto scene = std::make_unique<Storage>();
    auto active = [&](unsigned slot) { return slot * movers % objects < movers; };
    for (unsigned i = 0; i < objects; ++i)
        if (!scene->add(i, active(i))) return false;
    for (unsigned frame = 0; frame < warmup + frames; ++frame) {
        auto start = Clock::now();
        for (unsigned i = 0; i < batch; ++i) {
            scene->step();
            std::atomic_signal_fence(std::memory_order_acq_rel);
        }
        auto end = Clock::now();
        if (frame >= warmup)
            samples.times[samples.used++] = std::chrono::duration<double, std::nano>(end - start).count() / batch;
    }
    for (unsigned i = 0; i < objects; ++i) {
        const auto* p = scene->position(i);
        const auto steps = active(i) ? (warmup + frames) * batch : 0;
        if (!p || bool(scene->speed(i)) != active(i) || p->x != initial(i).x + steps * velocity(i).dx ||
            p->y != initial(i).y + steps * velocity(i).dy) return false;
    }
    return true;
}

// Every pair exchanges its moving member once per period. Period zero
// leaves all objects moving. The reference counts active steps per slot.
template<class Storage>
bool measure(Samples& samples, unsigned period) {
    auto scene = std::make_unique<Storage>();
    for (unsigned i = 0; i < count; ++i)
        if (!scene->add(i, !period || i % 2 == 0)) return false;
    for (unsigned frame = 0; frame < warmup + frames; ++frame) {
        auto start = Clock::now();
        if (period)
            for (unsigned i = 2 * (frame % period); i < count; i += 2 * period)
                if (!scene->toggle(i) || !scene->toggle(i + 1)) return false;
        scene->step();
        auto end = Clock::now();
        if (frame >= warmup)
            samples.times[samples.used++] = std::chrono::duration<double, std::micro>(end - start).count();
    }
    for (unsigned i = 0; i < count; ++i) {
        bool active = !period || i % 2 == 0;
        unsigned steps = 0;
        for (unsigned frame = 0; frame < warmup + frames; ++frame) {
            if (period && (i / 2) % period == frame % period) active = !active;
            steps += active;
        }
        const auto* p = scene->position(i);
        const auto* v = scene->speed(i);
        const auto delta = velocity(i);
        if (!p || bool(v) != active || (v && (v->dx != delta.dx || v->dy != delta.dy)) ||
            p->x != initial(i).x + steps * delta.dx || p->y != initial(i).y + steps * delta.dy)
            return false;
    }
    return true;
}
}

int main() {
    std::printf("slots=%u warmup=%u frames=%u runs_per_mode=2 fixed_bytes=%zu moving_bytes=%zu both_tables_bytes=%zu\n",
                count, warmup, frames, sizeof(Fixed), sizeof(Moving), sizeof(Tables));
    for (unsigned period : {0u, 128u, 4u, 1u}) {
        Samples fixed, tables;
        if (!measure<Fixed>(fixed, period) || !measure<Tables>(tables, period) ||
            !measure<Tables>(tables, period) || !measure<Fixed>(fixed, period)) {
            std::fprintf(stderr, "Membership or position mismatch at period %u\n", period);
            return 1;
        }
        std::ranges::sort(fixed.times);
        std::ranges::sort(tables.times);
        std::printf("moving=%u changed_per_frame=%u fixed_p50_us=%.3f fixed_p95_us=%.3f "
                    "tables_p50_us=%.3f tables_p95_us=%.3f speedup_p50=%.3f speedup_p95=%.3f\n",
                    period ? count / 2 : count, period ? count / period : 0,
                    fixed.median(), fixed.p95(), tables.median(), tables.p95(),
                    fixed.median() / tables.median(), fixed.p95() / tables.p95());
    }
    for (auto [objects, movers] : {std::pair{42u, 1u}, std::pair{128u, 128u}}) {
        Samples fixed, tables;
        using A = TypedSceneBench<128>;
        using B = TableBench<128>;
        if (!small<A>(fixed, objects, movers) || !small<B>(tables, objects, movers) ||
            !small<B>(tables, objects, movers) || !small<A>(fixed, objects, movers)) {
            std::fprintf(stderr, "Small-scene membership or position mismatch\n");
            return 1;
        }
        std::ranges::sort(fixed.times);
        std::ranges::sort(tables.times);
        std::printf("small_objects=%u moving=%u fixed_p50_ns=%.3f tables_p50_ns=%.3f\n",
                    objects, movers, fixed.median(), tables.median());
    }
}
