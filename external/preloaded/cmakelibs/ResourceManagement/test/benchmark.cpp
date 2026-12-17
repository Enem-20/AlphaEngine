// SPDX-License-Identifier: MIT
#include <ResourceManager.hpp>
#include <algorithm>
#include <array>
#include <barrier>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <thread>

namespace {
struct Asset {
    ResourceIdentity identity;
};
using Clock = std::chrono::steady_clock;

int cachedFile(const std::filesystem::path& path) {
    ResourceManager manager;
    const auto original = manager.readFile(path);
    if (!original) {
        std::fprintf(stderr, "%s\n", original.error().c_str());
        return 1;
    }
    constexpr std::size_t count = 200'000;
    std::array<double, 9> samples{};
    for (auto& sample : samples) {
        const auto start = Clock::now();
        for (std::size_t i = 0; i < count; ++i) {
            auto hit = manager.cachedFile(path);
            if (!hit || *hit != *original) std::abort();
        }
        sample = std::chrono::duration<double, std::nano>(Clock::now() - start).count() / count;
    }
    std::sort(samples.begin(), samples.end());
    std::printf("cachedFile (%zu path units): %.1f ns/op\n", path.native().size(), samples[samples.size()/2]);
    return 0;
}

double lookup(ResourceManager& manager, const std::vector<std::uint64_t>& keys, int workers) {
    constexpr std::size_t count = 100'000;
    std::array<double, 7> samples{};
    std::barrier gate(workers + 1);
    std::vector<std::jthread> threads;
    for (int i = 0; i < workers; ++i) {
        threads.emplace_back([&, offset = static_cast<std::size_t>(i) * 13] {
            for (std::size_t n = 0; n < samples.size(); ++n) {
                gate.arrive_and_wait();
                for (std::size_t j = 0; j < count; ++j) {
                    const auto key = keys[(j + offset) & (keys.size() - 1)];
                    if (!manager.getResource<Asset>(key)) std::abort();
                }
                gate.arrive_and_wait();
            }
        });
    }
    for (auto& sample : samples) {
        const auto start = Clock::now();
        gate.arrive_and_wait();
        gate.arrive_and_wait();
        const auto ns = std::chrono::duration<double, std::nano>(Clock::now() - start);
        sample = ns.count() / (static_cast<double>(count) * workers);
    }
    threads.clear();
    std::sort(samples.begin(), samples.end());
    return samples[samples.size() / 2];
}
}

int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]) == "--cache") return cachedFile(argv[2]);
    const bool batch = argc == 2 && std::string_view(argv[1]) == "--batch";
    if (argc != 1 && !batch) return 1;
    std::jthread([] {}).join();
    std::puts(batch ? "addResources" : "addResource");
    std::puts("entries   fill-ms   1 reader ns/op   4 readers ns/op");
    for (int size : {64, 1024, 8192, 32768}) {
        ResourceManager manager;
        std::vector<std::uint64_t> keys;
        keys.reserve(static_cast<std::size_t>(size));
        const auto start = Clock::now();
        std::vector<std::shared_ptr<Asset>> pending;
        if (batch) pending.reserve(static_cast<std::size_t>(size));
        for (int n = 0; n < size; ++n) {
            auto item = std::make_shared<Asset>();
            if (!item->identity.setName("asset-" + std::to_string(n))) std::abort();
            keys.push_back(item->identity.getNameHash());
            if (batch) pending.push_back(std::move(item));
            else if (!manager.addResource(item)) std::abort();
        }
        if (batch && !manager.addResources<Asset>(pending)) std::abort();
        pending.clear();
        const auto fill = std::chrono::duration<double, std::milli>(Clock::now() - start);
        std::shuffle(keys.begin(), keys.end(), std::mt19937{42});
        const auto single = lookup(manager, keys, 1);
        const auto parallel = lookup(manager, keys, 4);
        std::printf("%7d %9.2f %16.1f %17.1f\n", size, fill.count(), single, parallel);
    }
}
