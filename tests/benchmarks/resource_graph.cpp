#include <Alpha/Engine/Formats.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <concepts>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {
using namespace Alpha::Engine;
using Clock = std::chrono::steady_clock;
constexpr std::size_t uniqueItems = 64, slots = 2048, warmups = 3;
constexpr std::uint32_t selected = 5;

struct Item {
    std::uint32_t id;
    std::string name;
    std::array<std::uint32_t, 8> stats;
    bool operator==(const Item&) const = default;
};

struct Indexed {
    std::vector<Item> items;
    std::vector<std::uint32_t> indices;
    std::uint32_t active;
};
struct Copies {
    std::vector<Item> items;
    std::uint32_t active;
};
struct Shared {
    std::vector<std::shared_ptr<Item>> items;
    std::weak_ptr<Item> active;
};

double median(std::vector<double>& times) {
    std::ranges::sort(times);
    return (times[(times.size() - 1) / 2] + times[times.size() / 2]) / 2;
}

template<class T>
Status measure(const char* format, const char* label, const T& input, std::size_t samples) {
    std::vector<double> encode(samples), decode(samples);
    std::size_t size{};
    std::uint64_t checksum{};
    for (std::size_t i = 0; i < warmups + samples; ++i) {
        const auto start = Clock::now();
        auto bytes = serialize(input, format);
        const auto encoded = Clock::now();
        if (!bytes) return std::unexpected(std::move(bytes).error());
        auto loaded = deserialize<T>(*bytes, format);
        const auto decoded = Clock::now();
        if (!loaded) return std::unexpected(std::move(loaded).error());

        if (loaded->items.size() != input.items.size()) return fail("Incorrect item count");
        if constexpr (std::same_as<T, Shared>) {
            const auto active = loaded->active.lock();
            const auto& owner = loaded->items[selected];
            if (!active || active != owner || active == input.items[selected] ||
                active.owner_before(owner) || owner.owner_before(active))
                return fail("Incorrect weak pointer");
            for (std::size_t j = 0; j < slots; ++j) {
                const auto& item = loaded->items[j];
                const auto& first = loaded->items[j % uniqueItems];
                if (!item || item != first || item.owner_before(first) || first.owner_before(item) ||
                    *item != *input.items[j]) return fail("Lost identity or incorrect item");
                checksum += item->stats[j % item->stats.size()];
            }
        } else {
            if (loaded->items != input.items || loaded->active != selected) return fail("Incorrect inventory");
            if constexpr (std::same_as<T, Indexed>)
                if (loaded->indices != input.indices) return fail("Incorrect item indices");
            for (std::size_t j = 0; j < slots; ++j) {
                std::size_t index = j;
                if constexpr (std::same_as<T, Indexed>) index = loaded->indices[j];
                const auto& item = loaded->items[index];
                checksum += item.stats[j % item.stats.size()];
            }
        }
        if (i >= warmups) {
            size = bytes->size();
            encode[i - warmups] = std::chrono::duration<double, std::micro>(encoded - start).count();
            decode[i - warmups] = std::chrono::duration<double, std::micro>(decoded - encoded).count();
        }
    }
    std::printf("%s %-7s bytes=%zu encode_median_us=%.2f decode_median_us=%.2f checksum=%llu\n",
                format, label, size, median(encode), median(decode), static_cast<unsigned long long>(checksum));
    return {};
}

Status run(std::size_t samples) {
    Indexed indexed{{}, {}, selected};
    Copies copies{{}, selected};
    Shared shared;
    shared.items.reserve(slots);
    for (std::uint32_t id = 0; id < uniqueItems; ++id) {
        Item item{id, "Inventory item " + std::to_string(id), {}};
        for (std::uint32_t j = 0; j < item.stats.size(); ++j) item.stats[j] = 31 * id + j;
        indexed.items.push_back(item);
        shared.items.push_back(std::make_shared<Item>(item));
    }
    for (std::uint32_t j = 0; j < slots; ++j) {
        const std::uint32_t id = j % uniqueItems;
        indexed.indices.push_back(id);
        copies.items.push_back(indexed.items[id]);
        if (j >= uniqueItems) shared.items.push_back(shared.items[id]);
    }
    shared.active = shared.items[selected];
    std::printf("unique=%zu slots=%zu warmups=%zu samples=%zu\n", uniqueItems, slots, warmups, samples);
    for (const auto* format : {"asav", "json", "cbor"}) {
        if (auto s = measure(format, "indexed", indexed, samples); !s) return s;
        if (auto s = measure(format, "copies", copies, samples); !s) return s;
        if (auto s = measure(format, "shared", shared, samples); !s) return s;
    }
    return {};
}
}

int main(int argc, char** argv) {
    std::size_t samples = 21;
    if (argc > 1) {
        const std::string_view arg(argv[1]);
        const auto [end, error] = std::from_chars(arg.data(), arg.data() + arg.size(), samples);
        if (argc > 2 || error != std::errc{} || end != arg.data() + arg.size() || !samples || samples > 10000) {
            std::fputs("Usage: AlphaResourceGraphBenchmark [samples (1..10000)]\n", stderr);
            return 2;
        }
    }
    if (auto status = run(samples); !status) {
        std::fprintf(stderr, "%s\n", status.error().c_str());
        return 1;
    }
}
