// SPDX-License-Identifier: MIT
#include <ResourceMemory.hpp>

#include <algorithm>
#include <array>
#include <barrier>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <source_location>
#include <thread>

namespace {

void check(const auto& condition, std::source_location where = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "%s:%u: check failed\n", where.file_name(), where.line());
        std::abort();
    }
}

ResourceBlock take(ResourceResult<ResourceBlock> result) {
    check(result);
    return std::move(*result);
}

void validate(const ResourceMemory& memory) {
    const auto failures = memory.stats().failures;
    check(!memory.allocate(SIZE_MAX));
    check(!memory.allocate(1, 0));
    check(!memory.allocate(1, 3));
    check(!memory.allocate(1, SIZE_MAX));
    auto empty = take(memory.allocate(0));
    check(empty.data() == nullptr && empty.size() == 0);
    auto aligned = take(memory.allocate(43, 256));
    check(reinterpret_cast<std::uintptr_t>(aligned.data()) % 256 == 0);
    check(!aligned.shrink(44));
    check(aligned.size() == 43);
    aligned.data()[42] = std::byte{42};
    ResourceBlock block = std::move(aligned);
    check(aligned.size() == 0 && !aligned.data());
    auto other = take(memory.allocate(47));
    other = std::move(block);
    check(!block.data() && other.data()[42] == std::byte{42});
    check(memory.stats().allocations == !memory.isDefault());
    check(memory.stats().failures == (memory.isDefault() ? 0 : failures + 4));
    other.reset();
    other.reset();
    check(!memory.stats().used && !memory.stats().allocations);
}

void budget(ResourceMemory memory) {
    check(memory.stats().capacity == 1024);
    auto copy = memory;
    auto first = take(copy.allocate(1024, 1));
    first.data()[0] = std::byte{42};
    check(!memory.allocate(1));
    check(first.shrink(512) && first.data()[0] == std::byte{42});
    auto second = take(memory.allocate(512, 1));
    check(!copy.allocate(1));
    const auto stats = copy.stats();
    check(stats.allocations == 2 && stats.used == 1024 && stats.peak == 1024 && stats.failures == 2);
    check(stats.reserved == 1024 && stats.peakReserved == 1024);
    check(first.shrink(0));
    check(!first.data() && copy.stats().used == 512);
    second.reset();
    check(take(memory.allocate(1024, 1)).size() == 1024);
}

void fixedRanges() {
    alignas(256) std::array<std::byte, 1024> data;
    auto memory = ResourceMemory::fixed(data);
    {
        auto small = take(memory.allocate(1));
        check(memory.stats().reserved >= memory.stats().used);
        check(memory.stats().peakReserved == memory.stats().reserved);
    }
    check(memory.stats().reserved == 0);
    auto one = take(memory.allocate(33, 1));
    auto two = take(memory.allocate(32, 256));
    check(two.data() == data.data() + 256);
    auto gap = take(memory.allocate(223, 1));
    check(gap.data() == data.data() + 33);
    auto tail = take(memory.allocate(1024 - 288, 1));
    check(!memory.allocate(1));
    one.reset();
    two.reset();
    check(!memory.allocate(64, 1));
    gap.reset();
    auto merged = take(memory.allocate(288, 1));
    check(merged.data() == data.data());
    merged.reset();
    tail.reset();
    check(take(memory.allocate(1024, 1)).data() == data.data());
    memory = {};

    for (std::size_t n = 0; n < 64; ++n) {
        auto tiny = ResourceMemory::fixed(std::span(data).subspan(1, n));
        auto all = take(tiny.allocate(n, 1));
        check(!tiny.allocate(1));
        all.reset();
        check(take(tiny.allocate(n, 1)).size() == n);
    }
}

void stress(const ResourceMemory& memory) {
    constexpr int threads = 4;
    std::barrier gate(threads);
    std::array<std::jthread, threads> workers;
    for (int i = 0; i < threads; ++i) {
        workers[i] = std::jthread([&, copy = memory, i] {
            std::minstd_rand random(i + 1);
            std::array<ResourceBlock, 16> active;
            gate.arrive_and_wait();
            for (int j = 0; j < 5000; ++j) {
                const auto slot = random() % active.size();
                auto& block = active[slot];
                const auto tag = static_cast<std::byte>(i * active.size() + slot);
                if (block.size()) {
                    check(std::ranges::all_of(std::span(block.data(), block.size()),
                                              [tag](std::byte b) { return b == tag; }));
                    if (random() % 3) block.reset();
                    else (void)block.shrink(random() % block.size());
                    continue;
                }
                const auto size = 1 + random() % 128;
                const auto alignment = 1u << (random() % 8);
                auto result = copy.allocate(size, alignment);
                if (!result) continue;
                block = std::move(*result);
                check(reinterpret_cast<std::uintptr_t>(block.data()) % alignment == 0);
                std::fill_n(block.data(), size, tag);
            }
        });
    }
    for (auto& worker : workers) worker.join();
    const auto stats = memory.stats();
    check(!stats.used && !stats.allocations && stats.peak && stats.peak <= stats.capacity);
    check(!stats.reserved && stats.peakReserved >= stats.peak);
    check(memory.allocate(stats.capacity, 1));
}

}

int main() {
    validate({});
    check(!ResourceMemory::pool(SIZE_MAX));
    check(!ResourceMemory::pool(0)->allocate(1));
    check(!ResourceMemory::fixed({}).allocate(1));
    ResourceBlock survivor;
    {
        auto pool = ResourceMemory::pool(1024);
        check(pool);
        budget(*pool);
        validate(*pool);
        survivor = take(pool->allocate(1024, 1));
        survivor.data()[1023] = std::byte{42};
    }
    check(survivor.data()[1023] == std::byte{42});
    survivor.reset();

    fixedRanges();
    std::array<std::byte, 1026> data{};
    data.front() = data.back() = std::byte{13};
    auto fixed = ResourceMemory::fixed(std::span(data).subspan(1, 1024));
    auto dynamic = ResourceMemory::dynamic(1024);
    for (const auto& memory : {fixed, dynamic}) {
        budget(memory);
        validate(memory);
        stress(memory);
    }
    check(data.front() == std::byte{13} && data.back() == std::byte{13});
}
