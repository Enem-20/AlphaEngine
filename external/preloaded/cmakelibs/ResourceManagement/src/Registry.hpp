// SPDX-License-Identifier: MIT
#pragma once

#include "Resource.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstring>
#include <thread>
#if !defined(ALPHA_DISABLE_SIMD) && (defined(__SSE2__) || defined(_M_X64))
#  include <emmintrin.h>
#endif

namespace ResourceManagementDetail {

class Registry {
public:
    using Record = std::shared_ptr<Resource>;
    struct Key {
        std::uint64_t type, name;
        bool operator==(const Key&) const = default;
        std::size_t hash() const noexcept {
            return static_cast<std::size_t>(std::rotl(type, 17) ^ name);
        }
    };

private:
    struct Item {
        Key key;
        Record record;
    };
    struct Bucket {
        std::vector<Item> items;
        std::string tags;

        static char tag(Key key) {
            return static_cast<char>((key.hash() * 0x9e3779b97f4a7c15ULL) >> 56);
        }

        std::size_t find(Key key) const {
            std::size_t i = 0;
            const auto count = items.size();
            if (count >= 8) {
                const auto needle = tag(key);
#if !defined(ALPHA_DISABLE_SIMD) && (defined(__SSE2__) || defined(_M_X64))
                const auto pattern = _mm_set1_epi8(needle);
                for (; i + 16 <= count; i += 16) {
                    const auto block = _mm_loadu_si128(reinterpret_cast<const __m128i*>(tags.data() + i));
                    auto hits = static_cast<unsigned>(_mm_movemask_epi8(_mm_cmpeq_epi8(block, pattern)));
                    while (hits) {
                        const auto index = i + std::countr_zero(hits);
                        if (items[index].key == key) return index;
                        hits &= hits - 1;
                    }
                }
#endif
                constexpr auto ones = 0x0101010101010101ULL;
                const auto repeated = ones * static_cast<unsigned char>(needle);
                for (; i + 8 <= count; i += 8) {
                    std::uint64_t block;
                    std::memcpy(&block, tags.data() + i, sizeof(block));
                    if constexpr (std::endian::native == std::endian::big) block = std::byteswap(block);
                    const auto x = block ^ repeated;
                    auto hits = (x - ones) & ~x & (ones << 7);
                    while (hits) {
                        const auto index = i + std::countr_zero(hits) / 8;
                        if (items[index].key == key) return index;
                        hits &= hits - 1;
                    }
                }
            }
            for (; i < count; ++i) if (items[i].key == key) return i;
            return count;
        }

        Bucket() = default;
        Bucket(const Bucket* old, Key key, const Record& value) {
            if (old) {
                const auto index = old->find(key);
                const auto size = old->items.size();
                items.reserve(size + bool(value) - (index < size));
                items.insert(items.end(), old->items.begin(), old->items.begin() + index);
                tags = old->tags;
                if (index < size) {
                    items.insert(items.end(), old->items.begin() + index + 1, old->items.end());
                    tags.erase(index, 1);
                }
            }
            if (value) {
                items.push_back({key, value});
                tags.push_back(tag(key));
            }
        }
    };
    static constexpr std::size_t width = 32;
    using Page = std::array<std::shared_ptr<const Bucket>, width>;
    struct Table {
        std::array<std::shared_ptr<const Page>, width> pages{};
        Table* retiredNext{};

        const Record* find(Key key) const {
            const auto& page = pages[key.hash() % width];
            if (!page) return {};
            const auto& bucket = (*page)[key.hash() / width % width];
            if (!bucket) return {};
            const auto index = bucket->find(key);
            return index == bucket->items.size() ? nullptr : &bucket->items[index].record;
        }

        bool matches(Key key, const Record& expected) const {
            const auto* record = find(key);
            return record ? *record == expected : !expected;
        }

        void set(Key key, const Record& value) {
            auto& previous = pages[key.hash() % width];
            auto page = previous ? std::make_shared<Page>(*previous) : std::make_shared<Page>();
            auto& bucket = (*page)[key.hash() / width % width];
            if (!value && bucket && bucket->items.size() == 1) {
                bucket.reset();
                if (std::none_of(page->begin(), page->end(), [](const auto& cell) { return bool(cell); }))
                    page.reset();
            } else {
                bucket = std::make_shared<Bucket>(bucket.get(), key, value);
            }
            previous = std::move(page);
        }
    };

    struct alignas(64) Slot {
        std::atomic<Table*> held;
        Slot* next;
    };
    static_assert(std::atomic<Table*>::is_always_lock_free && std::atomic<Slot*>::is_always_lock_free);
    inline static Table empty{{}, nullptr};
    alignas(64) std::atomic<Table*> root{&empty};
    std::array<std::atomic<Slot*>, 16> lanes{};
    alignas(64) std::atomic<Table*> retired{};

    Slot* protect(Table* table) {
        const auto id = std::hash<std::thread::id>{}(std::this_thread::get_id());
        auto& slots = lanes[id % lanes.size()];
        for (;;) {
            auto* head = slots.load();
            for (auto* slot = head; slot; slot = slot->next) {
                if (slot->held.load(std::memory_order_relaxed)) continue;
                Table* empty = nullptr;
                if (slot->held.compare_exchange_strong(empty, table)) return slot;
            }
            auto* slot = new Slot{table, head};
            if (slots.compare_exchange_strong(head, slot)) return slot;
            delete slot;
        }
    }

    Slot* findHolder(const Table* table) const {
        for (const auto& slots : lanes)
            for (auto* slot = slots.load(); slot; slot = slot->next)
                if (slot->held.load() == table) return slot;
        return nullptr;
    }

    void retire(Table* table) {
        if (table == &empty) return;
        table->retiredNext = retired.load();
        while (!retired.compare_exchange_weak(table->retiredNext, table)) {}
    }

    void collect() {
        if (!retired.load()) return;
        bool again;
        do {
            again = false;
            auto* table = retired.exchange(nullptr);
            while (table) {
                auto* next = table->retiredNext;
                auto* slot = findHolder(table);
                if (!slot) delete table;
                else {
                    retire(table);
                    if (slot->held.load() != table) again = true;
                }
                table = next;
            }
        } while (again);
    }

    struct View {
        Registry& registry;
        Table* table;
        Slot* slot{};

        explicit View(Registry& owner)
            : registry(owner), table(owner.root.load()) {
            if (table == &empty) return;
            slot = owner.protect(table);
            while (auto* current = owner.root.load()) {
                if (table == current) break;
                slot->held.store(table = current);
            }
        }
        View(const View&) = delete;
        ~View() {
            if (!slot) return;
            slot->held.store(nullptr, std::memory_order_release);
            registry.collect();
        }

        bool publish(std::unique_ptr<Table> next) {
            auto* expected = table;
            if (!registry.root.compare_exchange_strong(expected, next.get())) return false;
            next.release();
            registry.retire(table);
            return true;
        }
    };

public:
    class Batch {
        friend class Registry;
        std::array<std::shared_ptr<Bucket>, width * width> buckets{};
    public:
        bool append(Key key, Record record) {
            auto& bucket = buckets[key.hash() % buckets.size()];
            if (!bucket) bucket = std::make_shared<Bucket>();
            if (bucket->find(key) != bucket->items.size()) return false;
            bucket->items.push_back({key, std::move(record)});
            bucket->tags.push_back(Bucket::tag(key));
            return true;
        }
    };

    ~Registry() {
        if (auto* current = root.load(); current != &empty) delete current;
        collect();
        for (auto& slots : lanes) {
            auto* slot = slots.load();
            while (slot) {
                auto* next = slot->next;
                delete slot;
                slot = next;
            }
        }
    }

    Record get(Key key) {
        View view(*this);
        const auto* record = view.table->find(key);
        return record ? *record : nullptr;
    }

    template<class Inspect>
    auto read(Key key, Inspect inspect) {
        View view(*this);
        const auto* record = view.table->find(key);
        return inspect(record ? record->get() : nullptr);
    }

    bool replace(Key key, const Record& expected, const Record& value) {
        for (;;) {
            View view(*this);
            if (!view.table->matches(key, expected)) return false;
            auto next = std::make_unique<Table>(view.table->pages);
            next->set(key, value);
            if (view.publish(std::move(next))) return true;
        }
    }

    bool insert(const Batch& batch) {
        for (;;) {
            View view(*this);
            auto next = std::make_unique<Table>(view.table->pages);
            for (std::size_t p = 0; p < width; ++p) {
                const auto& base = view.table->pages[p];
                std::shared_ptr<Page> page;
                for (std::size_t b = 0; b < width; ++b) {
                    const auto& added = batch.buckets[b * width + p];
                    if (!added) continue;
                    if (!page) page = base ? std::make_shared<Page>(*base) : std::make_shared<Page>();
                    auto& slot = (*page)[b];
                    if (!slot) {
                        slot = added;
                        continue;
                    }
                    for (const auto& item : added->items)
                        if (slot->find(item.key) != slot->items.size()) return false;
                    auto merged = std::make_shared<Bucket>();
                    auto& items = merged->items;
                    items.reserve(slot->items.size() + added->items.size());
                    items.insert(items.end(), slot->items.begin(), slot->items.end());
                    items.insert(items.end(), added->items.begin(), added->items.end());
                    merged->tags = slot->tags + added->tags;
                    slot = std::move(merged);
                }
                if (page) next->pages[p] = std::move(page);
            }
            if (view.publish(std::move(next))) return true;
        }
    }

    ResourceStatus rename(Key from, Key to, const Record& expected, const Record& replacement) {
        for (;;) {
            View view(*this);
            if (!view.table->matches(from, expected))
                return std::unexpected("Resource registration changed");
            if (view.table->find(to))
                return std::unexpected("Resource name is already in use or collides");
            auto next = std::make_unique<Table>(view.table->pages);
            next->set(from, {});
            next->set(to, replacement);
            if (view.publish(std::move(next))) return {};
        }
    }

    template<class Inspect> void inspectRecords(Inspect inspect) {
        View view(*this);
        for (const auto& page : view.table->pages) {
            if (!page) continue;
            for (const auto& bucket : *page)
                if (bucket) for (const auto& item : bucket->items) inspect(item.record);
        }
    }

    std::vector<Record> records() {
        std::vector<Record> result;
        inspectRecords([&](const Record& record) { result.push_back(record); });
        return result;
    }

    void clear() {
        retire(root.exchange(&empty));
        collect();
    }
};

}
