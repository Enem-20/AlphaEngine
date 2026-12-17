#include <Alpha/Engine/Runtime.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string_view>
#include <vector>

#ifndef ALPHA_BENCH_RESOURCES
extern "C" const Alpha::Engine::Module* alphaModule_AlphaResources() noexcept;
extern "C" const Alpha::Engine::Module* alphaModule_AlphaLua() noexcept;
#endif

namespace {
using namespace Alpha::Engine;
using Clock = std::chrono::steady_clock;

constexpr std::size_t warmup = 80, samples = 151;
constexpr float dt = 1.f / 64;

Status measure(const char* executable, std::size_t workers, std::size_t count, std::size_t steps) {
    auto bin = detail::executableDirectory(executable);
    if (!bin) return std::unexpected(std::move(bin).error());
    auto runtime = Runtime::create({.workers = workers, .assetRoot = *bin / "benchmarks", .headless = true});
    if (!runtime) return std::unexpected(std::move(runtime).error());
#ifdef ALPHA_BENCH_RESOURCES
    for (const auto* module : {ALPHA_BENCH_RESOURCES, ALPHA_BENCH_LUA})
        if (auto status = runtime->loadModule(*bin / "modules" / module); !status) return status;

#else
    for (auto entry : {alphaModule_AlphaResources, alphaModule_AlphaLua})
        if (auto status = runtime->loadBuiltin(entry); !status) return status;
#endif
    std::vector<GameObject*> objects;
    objects.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        auto object = runtime->createObject(std::to_string(steps));
        if (!object) return std::unexpected(std::move(object).error());
        auto attached = (*object)->addBehaviour("Lua", "update.lua");
        if (!attached) return std::unexpected(std::move(attached).error());
        objects.push_back(*object);
    }

    for (std::size_t i = 0; i < warmup; ++i)
        if (auto status = runtime->tick(dt); !status) return status;
    std::array<double, samples> times;
    for (auto& elapsed : times) {
        const auto start = Clock::now();
        if (auto status = runtime->tick(dt); !status) return status;
        elapsed = std::chrono::duration<double, std::micro>(Clock::now() - start).count();
    }

    for (const auto* object : objects) {
        const auto p = object->transform().position;
        double expected = static_cast<double>(object->id());
        for (std::size_t i = 1; i <= steps; ++i) expected = expected * 0.999 + i * double(dt);
        if (p.x != static_cast<float>(object->id()) || p.y != warmup + samples ||
            !std::isfinite(p.z) || std::abs(p.z - expected) > 1e-5 * std::max(expected, 1.0))
            return fail("Unexpected Lua result or missed update");
    }
    std::ranges::sort(times);
    std::printf("workers=%zu objects=%zu iterations=%zu warmup=%zu samples=%zu median_us=%.2f p95_us=%.2f\n",
                runtime->jobs().workerCount(), count, steps, warmup, samples,
                times[samples / 2], times[samples * 95 / 100]);
    return {};
}
}

int main(int argc, char** argv) {
    std::array<std::size_t, 3> options{0, 1024, 0};
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        std::size_t value{};
        const auto [end, error] = std::from_chars(arg.data(), arg.data() + arg.size(), value);
        if (i > 3 || error != std::errc{} || end != arg.data() + arg.size() || (i == 2 && !value)) {
            std::fputs("Usage: AlphaLuaBenchmark [workers [objects [iterations]]]\n", stderr);
            return 2;
        }
        options[i - 1] = value;
    }
    if (auto result = measure(argv[0], options[0], options[1], options[2]); !result) {
        std::fprintf(stderr, "%s\n", result.error().c_str());
        return 1;
    }
}
