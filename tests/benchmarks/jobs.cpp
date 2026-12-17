#include <Alpha/Engine/Jobs.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <string_view>
#include <vector>

namespace {

using namespace Alpha::Engine;
using Clock = std::chrono::steady_clock;

constexpr std::size_t tasks = 4096, chunk = 64, count = tasks * chunk;
constexpr std::size_t warmups = 3, samples = 15;
using Times = std::array<double, samples>;

Status run(std::size_t workers) {
    auto jobs = Jobs::create(workers);
    if (!jobs) return std::unexpected(std::move(jobs).error());
    std::printf("workers=%zu elements=%zu warmups=%zu samples=%zu\n",
                jobs->workerCount(), count, warmups, samples);

    constexpr float dt = 1.0f / 64;
    std::vector<float> initial(count), position(count), velocity(count), expected(count);
    for (std::size_t i = 0; i < count; ++i) {
        initial[i] = static_cast<float>(i % 4096);
        velocity[i] = static_cast<float>(1 + i % 37);
        expected[i] = initial[i] + velocity[i] * dt;
    }
    auto update = [&](std::size_t i) { position[i] += velocity[i] * dt; };

    std::vector<std::future<void>> pending(tasks);
    auto submit = [&]() -> Status {
        for (std::size_t t = 0; t < tasks; ++t) {
            pending[t] = jobs->submit([&, t] {
                for (std::size_t i = t * chunk; i < (t + 1) * chunk; ++i) update(i);
            });
        }
        for (auto& result : pending) {
            if (!result.valid()) return fail("Invalid job future");
            result.get();
        }
        return {};
    };

    Times automatic{}, fixed{}, large{}, submitted{};
    for (std::size_t round = 0; round < warmups + samples; ++round) {
        auto measure = [&](Times& times, auto operation) -> Status {
            std::ranges::copy(initial, position.begin());
            const auto start = Clock::now();
            auto result = operation();
            const auto elapsed = Clock::now() - start;
            if (auto status = jobs->waitIdle(); !status) return status;
            if (!result) return result;
            if (position != expected) return fail("Incorrect position data");
            if (round >= warmups)
                times[round - warmups] = std::chrono::duration<double, std::micro>(elapsed).count();
            return {};
        };
        if (auto status = measure(automatic, [&] { return jobs->parallelFor(count, update); }); !status)
            return status;
        if (auto status = measure(fixed, [&] { return jobs->parallelFor(count, update, chunk); }); !status)
            return status;
        if (auto status = measure(large, [&] { return jobs->parallelFor(count, update, 8192); }); !status)
            return status;
        if (auto status = measure(submitted, submit); !status) return status;
    }
    auto report = [](const char* label, Times& times) {
        std::ranges::sort(times);
        std::printf("%-24s median %.2f us\n", label, times[samples / 2]);
    };
    report("parallelFor default", automatic);
    report("parallelFor grain=64", fixed);
    report("parallelFor grain=8192", large);
    report("submit 4096 + get", submitted);
    return {};
}

}

int main(int argc, char** argv) {
    std::size_t workers = 0;
    if (argc > 1) {
        const std::string_view arg(argv[1]);
        const auto* end = arg.data() + arg.size();
        const auto [pos, error] = std::from_chars(arg.data(), end, workers);
        if (argc > 2 || error != std::errc{} || pos != end) {
            std::fputs("Usage: jobs [workers]\n", stderr);
            return 2;
        }
    }
    if (auto result = run(workers); !result) {
        std::fprintf(stderr, "%s\n", result.error().c_str());
        return 1;
    }
}
