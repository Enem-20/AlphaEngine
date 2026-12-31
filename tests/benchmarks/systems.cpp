#include <Alpha/Engine/SceneApplication.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>

namespace {
using namespace Alpha::Engine;
using Clock = std::chrono::steady_clock;
constexpr unsigned emitters = 4, particles = 32768, warmup = 40, frames = 300;
constexpr float dt = 1.f / 64;

struct Particle {
    float x, y, z, vx, vy, vz;
    bool operator==(const Particle&) const = default;
};

struct Scene {
    std::array<std::vector<Particle>, emitters> output;
    unsigned revision() const { return 1; }
};

struct Environment {
    struct Resource { float wind{1.25f}, gravity{9.75f}, drag{.35f}, bounce{.8f}; };
    Status start(Runtime&, Scene&) { return {}; }
};

template<unsigned Index>
struct Emitter {
    struct Resource {
        std::vector<Particle> points;
        unsigned steps{};
    };
    Status start(Runtime&, Scene&, Resource& data) {
        data.points.reserve(particles);
        unsigned seed = 153u + Index;
        auto sample = [&] {
            seed = seed * 1664525u + 1013904223u;
            return float(seed >> 16) / 65536.f;
        };
        for (unsigned i = 0; i < particles; ++i)
            data.points.push_back({sample(), 1 + 8 * sample(), sample(),
                                   8 * sample() - 4, 6 * sample(), 8 * sample() - 4});
        return {};
    }
    static Status update(float step, const Environment::Resource& env, Resource& data) {
        for (auto& p : data.points) {
            p.vx += (env.wind - env.drag * p.vx) * step;
            p.vy -= (env.gravity + env.drag * p.vy) * step;
            p.vz -= env.drag * p.vz * step;
            p.x += p.vx * step;
            p.y += p.vy * step;
            p.z += p.vz * step;
            if (p.y < 0) {
                p.y = -p.y;
                p.vy = -p.vy * env.bounce;
            }
        }
        ++data.steps;
        return {};
    }
    // The owner reads each private resource once, after all timed updates.
    Status draw(Runtime&, Scene& scene, Resource& data) {
        if (data.steps != warmup + frames || data.points.size() != particles)
            return fail("Wrong system step or particle count");
        scene.output[Index] = std::move(data.points);
        return {};
    }
};

using Systems = Game::SystemRegistry<Environment, Emitter<0>, Emitter<1>, Emitter<2>, Emitter<3>>;
static_assert(Systems::accepts<Scene, int>);

struct Timings {
    std::array<double, 2 * frames> values{};
    unsigned count{};
    double median() const { return (values[frames - 1] + values[frames]) * .5; }
    double p95() const { return values[(values.size() * 95 - 1) / 100]; }
};

Status measure(unsigned workers, Timings& times, Scene& reference) {
    auto runtime = Runtime::create({.workers = workers, .headless = true});
    if (!runtime) return fail(runtime.error());
    if (runtime->jobs().workerCount() != workers) return fail("Requested worker count unavailable");
    Scene scene;
    Systems::Pipeline pipeline;
    if (auto status = pipeline.sync(*runtime, scene); !status) return status;
    for (unsigned frame = 0; frame < warmup + frames; ++frame) {
        const auto start = Clock::now();
        auto status = pipeline.update(*runtime, scene, dt, 0);
        const auto end = Clock::now();
        if (!status) return status;
        if (frame >= warmup)
            times.values[times.count++] = std::chrono::duration<double, std::micro>(end - start).count();
    }
    if (workers > 1 && runtime->jobs().lastDispatch().participants != workers)
        return fail("Expected one parallel group of four emitters");
    if (auto status = pipeline.draw(*runtime, scene); !status) return status;
    if (reference.output.front().empty()) {
        for (const auto& group : scene.output)
            for (const auto& p : group)
                if (!(p.y >= 0 && std::isfinite(p.x + p.y + p.z + p.vx + p.vy + p.vz)))
                    return fail("Invalid reference particle");
        reference = std::move(scene);
    } else if (scene.output != reference.output) return fail("Particle state differs from serial run");
    return {};
}

Status run() {
    Scene reference;
    Timings serial, parallel;
    // Alternate the order to reduce bias from CPU frequency and cache warmup.
    for (unsigned workers : {1u, emitters, emitters, 1u})
        if (auto s = measure(workers, workers == 1 ? serial : parallel, reference); !s) return s;
    std::ranges::sort(serial.values);
    std::ranges::sort(parallel.values);
    std::printf("systems=%u verified_particles=%u warmup=%u frames=%u runs_per_mode=2\n",
                emitters, emitters * particles, warmup, frames);
    std::printf("workers=1 median_us=%.3f p95_us=%.3f\n", serial.median(), serial.p95());
    std::printf("workers=%u median_us=%.3f p95_us=%.3f\n", emitters, parallel.median(), parallel.p95());
    std::printf("speedup_median=%.3f speedup_p95=%.3f\n",
                serial.median() / parallel.median(), serial.p95() / parallel.p95());
    return {};
}
}

int main() {
    if (auto result = run(); !result) {
        std::fprintf(stderr, "%s\n", result.error().c_str());
        return 1;
    }
}
