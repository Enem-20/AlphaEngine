#include <Alpha/Engine/Jobs.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <map>
#include <string_view>
#include <utility>
#include <vector>

namespace {
using namespace Alpha::Engine;
using Clock = std::chrono::steady_clock;
constexpr std::size_t elements = 8192, warmups = 48;
enum class Load { cheap, heavy, skewed, changing };

std::uint32_t work(std::size_t i, Load load) {
    const int rounds = load == Load::heavy ? 256 : load == Load::skewed && i < elements / 8 ? 512 : 1;
    auto x = static_cast<std::uint32_t>(i + 1);
    for (int j = 0; j < rounds; ++j) {
        x ^= x >> 16;
        x *= 0x7feb352du;
        x ^= x >> 15;
    }
    return x | 1u;
}

struct Sample {
    double time;
    std::size_t participants, grain;
};

void report(const char* mode, const char* phase, std::vector<Sample>& samples) {
    std::map<std::size_t, std::size_t> budgets;
    for (const auto& item : samples) ++budgets[item.participants];
    const auto first = samples.front(), last = samples.back();
    std::ranges::sort(samples, {}, &Sample::time);
    auto percentile = [&](std::size_t p) { return samples[(samples.size() * p - 1) / 100].time; };
    std::printf("%-8s %-16s p50_us=%.2f p95_us=%.2f first_us=%.2f first_budget=%zu last_budget=%zu "
                "last_grain=%zu budgets=",
                mode, phase, percentile(50), percentile(95), first.time, first.participants,
                last.participants, last.grain);
    for (auto [participants, occurrences] : budgets)
        std::printf("%zu:%zu ", participants, occurrences);
    std::putchar('\n');
}

template<Load pattern>
Status measure(Jobs& jobs, std::size_t count, bool adaptive) {
    constexpr std::array changing{Load::cheap, Load::heavy, Load::cheap};
    constexpr std::array names{"cheap", "heavy", "skewed",
                               "change/cheap", "change/heavy", "change/cheap2"};
    std::vector<std::uint32_t> output(elements);
    std::vector<Sample> samples(count);
    Load current = pattern;
    auto update = [&](std::size_t i) { output[i] += work(i, current); };
    for (std::size_t phase = 0; phase < (pattern == Load::changing ? changing.size() : 1); ++phase) {
        if constexpr (pattern == Load::changing) current = changing[phase];
        const auto skip = phase == 0 ? warmups : 0;
        std::ranges::fill(output, 0u);
        for (std::size_t step = 0; step < skip + count; ++step) {
            auto start = Clock::now();
            auto result = jobs.parallelFor(elements, update);
            auto elapsed = Clock::now() - start;
            if (!result) return result;
            if (step >= skip) {
                const auto dispatch = jobs.lastDispatch();
                samples[step - skip] = {std::chrono::duration<double, std::micro>(elapsed).count(),
                                        dispatch.participants, dispatch.grain};
            }
        }
        if (auto idle = jobs.waitIdle(); !idle) return idle;
        for (std::size_t i = 0; i < elements; ++i)
            if (output[i] != work(i, current) * static_cast<std::uint32_t>(skip + count))
                return fail("Incorrect parallelFor output");
        report(adaptive ? "adaptive" : "fixed", names[static_cast<std::size_t>(pattern) + phase], samples);
    }
    return {};
}

Status run(std::size_t workers, std::size_t samples) {
    auto jobs = Jobs::create(workers);
    if (!jobs) return std::unexpected(std::move(jobs).error());
    std::printf("workers=%zu elements=%zu warmups=%zu samples_per_phase=%zu "
                "budgets=participant_limit:dispatch_count\n",
                jobs->workerCount(), elements, warmups, samples);
    for (bool adaptive : {false, true}) {
        jobs->setAdaptive(adaptive);
        if (auto result = measure<Load::cheap>(*jobs, samples, adaptive); !result) return result;
        if (auto result = measure<Load::heavy>(*jobs, samples, adaptive); !result) return result;
        if (auto result = measure<Load::skewed>(*jobs, samples, adaptive); !result) return result;
        if (auto result = measure<Load::changing>(*jobs, samples, adaptive); !result) return result;
    }
    return {};
}
}

int main(int argc, char** argv) {
    std::size_t workers = 0, samples = 151;
    auto parse = [](std::string_view arg, std::size_t& value) {
        auto end = arg.data() + arg.size();
        auto [pos, error] = std::from_chars(arg.data(), end, value);
        return error == std::errc{} && pos == end;
    };
    if (argc > 3 || (argc > 1 && !parse(argv[1], workers)) ||
        (argc > 2 && !parse(argv[2], samples)) || !samples || samples > 100000) {
        std::fputs("Usage: AlphaAdaptiveBenchmark [workers=0] [samples=151]\n", stderr);
        return 2;
    }
    if (auto result = run(workers, samples); !result) {
        std::fprintf(stderr, "%s\n", result.error().c_str());
        return 1;
    }
}
