#include <Alpha/Contracts/Rectangle.hpp>
#include <Alpha/Engine/Runtime.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <vector>

namespace {
using namespace Alpha::Engine;
using Clock = std::chrono::steady_clock;
constexpr std::size_t count = 65536, samples = 7;
constexpr int visits = 40;

template<int Index>
struct Counter {
    static constexpr auto type = Index == 0 ? "benchmark.Counter.Alpha" :
                                 Index == 1 ? "benchmark.Counter.Beta" : "benchmark.Counter.Gamma";
    int value{};
};

struct Missing {
    static constexpr auto type = "benchmark.Counter.Delta";
    int value{};
};

Status measure(double& setup, double& lookup, double& miss) {
    auto engine = Runtime::create({.workers = 1, .headless = true});
    if (!engine) return std::unexpected(std::move(engine).error());
    std::vector<GameObject*> objects;
    objects.reserve(count);
    auto start = Clock::now();
    for (std::size_t i = 0; i < count; ++i) {
        auto created = engine->createObject("Box");
        if (!created) return std::unexpected(std::move(created).error());
        auto* object = *created;
        if (auto added = object->addComponent<Rectangle>(); !added)
            return std::unexpected(std::move(added).error());
        if (auto added = object->addComponent<Counter<0>>(); !added)
            return std::unexpected(std::move(added).error());
        if (auto added = object->addComponent<Counter<1>>(); !added)
            return std::unexpected(std::move(added).error());
        if (auto added = object->addComponent<Counter<2>>(); !added)
            return std::unexpected(std::move(added).error());
        objects.push_back(object);
    }
    const auto ready = Clock::now();
    for (int pass = 0; pass < visits; ++pass) {
        for (auto* object : objects) {
            ++object->getComponent<Counter<2>>()->value;
            --object->getComponent<Rectangle>()->g;
        }
    }
    const auto end = Clock::now();
    for (int pass = 0; pass < visits; ++pass)
        for (auto* object : objects)
            if (object->getComponent<Missing>()) return fail("Unexpected component");
    const auto absent = Clock::now();
    for (auto* object : objects) {
        if (object->getComponent<Counter<2>>()->value != visits ||
            object->getComponent<Rectangle>()->g != 255 - visits)
            return fail("Component value mismatch");
    }
    setup = std::chrono::duration<double, std::milli>(ready - start).count();
    lookup = std::chrono::duration<double, std::milli>(end - ready).count();
    miss = std::chrono::duration<double, std::milli>(absent - end).count();
    return {};
}
}

int main() {
    std::array<double, samples> setup{}, lookup{}, miss{};
    for (std::size_t i = 0; i < samples; ++i) {
        if (auto result = measure(setup[i], lookup[i], miss[i]); !result) {
            std::fprintf(stderr, "%s\n", result.error().c_str());
            return 1;
        }
    }
    std::ranges::sort(setup);
    std::ranges::sort(lookup);
    std::ranges::sort(miss);
    std::printf("objects=%zu components=4 passes=%d samples=%zu\n", count, visits, samples);
    std::printf("create median %.2f ms, lookup and update median %.2f ms\n",
                setup[samples / 2], lookup[samples / 2]);
    std::printf("absent component median %.2f ms\n", miss[samples / 2]);
}
