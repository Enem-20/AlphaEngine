#pragma once
#include <Alpha/Contracts/Transform.hpp>
#include <algorithm>
#include <cmath>
#include <span>
#include <type_traits>
#if !ALPHA_PS1
#include <memory>
#include <vector>
#endif

namespace Alpha::Engine {
struct SpatialBounds {
    Vec3 min{}, max{};

    static constexpr SpatialBounds around(Vec3 center, Vec3 half) {
        return {{center.x - half.x, center.y - half.y, center.z - half.z},
                {center.x + half.x, center.y + half.y, center.z + half.z}};
    }
    bool valid() const {
        return min.x <= max.x && min.y <= max.y && min.z <= max.z && std::isfinite(min.x) && std::isfinite(min.y) &&
               std::isfinite(min.z) && std::isfinite(max.x) && std::isfinite(max.y) && std::isfinite(max.z);
    }
    bool intersects(const SpatialBounds& b) const {
        return min.x <= b.max.x && max.x >= b.min.x && min.y <= b.max.y && max.y >= b.min.y && min.z <= b.max.z &&
               max.z >= b.min.z;
    }
    void include(const SpatialBounds& b) {
        min = {std::min(min.x, b.min.x), std::min(min.y, b.min.y), std::min(min.z, b.min.z)};
        max = {std::max(max.x, b.max.x), std::max(max.y, b.max.y), std::max(max.z, b.max.z)};
    }
};

struct SpatialItem {
    SpatialBounds bounds;
    unsigned index{}, layer{~0u};
    bool dynamic{};
};

// The parametric range [0,maxT] supports both finite displacement casts
// (maxT=1) and rays towards a directional light (maxT=+infinity).
class SpatialRay {
    Vec3 origin_, inverse_, padding_;
    float maxT_;

  public:
    SpatialRay(Vec3 origin, Vec3 direction, float maxT, Vec3 padding = {})
        : origin_(origin), padding_(padding), maxT_(maxT) {
        auto inverse = [](float d) { return d == 0 ? 0.f : 1.f / d; };
        inverse_ = {inverse(direction.x), inverse(direction.y), inverse(direction.z)};
    }
    bool operator()(const SpatialBounds& box) const {
        float first = 0, last = maxT_;
        auto slab = [&](float p, float inv, float lo, float hi) {
            if (!inv) return p >= lo && p <= hi;
            const float a = (lo - p) * inv, b = (hi - p) * inv;
            first = std::max(first, std::min(a, b));
            last = std::min(last, std::max(a, b));
            return first <= last;
        };
        return maxT_ >= 0 && slab(origin_.x, inverse_.x, box.min.x - padding_.x, box.max.x + padding_.x) &&
               slab(origin_.y, inverse_.y, box.min.y - padding_.y, box.max.y + padding_.y) &&
               slab(origin_.z, inverse_.z, box.min.z - padding_.z, box.max.z + padding_.z);
    }
};

namespace spatial {
constexpr unsigned none = ~0u;
class SceneBuild;
struct Entry {
    SpatialBounds bounds;
    unsigned index, layer, next;
};
struct Node {
    SpatialBounds bounds;
    unsigned first, end, escape, layers;
};
struct Cell {
    int x{}, y{}, z{};
    bool operator==(const Cell&) const = default;
};
struct Data {
    std::span<Entry> entries;
    std::span<Node> nodes;
    std::span<unsigned> grid, lookup;
    unsigned size{}, fixed{}, branches{}, large{none}, generation{};
    float scale{};
    struct Margin {
        unsigned char x{}, y{}, z{};
    } margin{};
    bool dense{};

    void clear() {
        ++generation;
        size = fixed = branches = 0;
        large = none;
        margin = {};
        dense = false;
    }
    // Median split, at most eight items per leaf. Non-root leaves have at
    // least four entries, so at most capacity/2 + 1 nodes are required.
    void partition(unsigned first, unsigned end) {
        auto& node = nodes[branches++];
        node = {entries[first].bounds, first, end, 0, entries[first].layer};
        for (auto i = first + 1; i < end; ++i) {
            node.bounds.include(entries[i].bounds);
            node.layers |= entries[i].layer;
        }
        if (end - first > 8) {
            const auto& b = node.bounds;
            const float x = b.max.x - b.min.x, y = b.max.y - b.min.y, z = b.max.z - b.min.z;
            auto axis = x >= y && x >= z ? &Vec3::x : y >= z ? &Vec3::y : &Vec3::z;
            const unsigned middle = first + (end - first) / 2;
            auto center = [axis](const Entry& e) { return e.bounds.min.*axis * .5f + e.bounds.max.*axis * .5f; };
            auto* begin = entries.data();
            std::nth_element(begin + first, begin + middle, begin + end,
                             [&](const Entry& a, const Entry& b) { return center(a) < center(b); });
            partition(first, middle);
            partition(middle, end);
        }
        node.escape = branches;
    }

    // A dynamic item lives in just its minimum cell. Visit one preceding
    // cell on axes it straddles. Oversized items use a separate list.
    bool cell(Vec3 p, Cell& c) const {
        auto coord = [&](float v, int& dst) {
            v *= scale;
            if (!(v > -1e9f && v < 1e9f)) return false;
            dst = int(v) - (float(int(v)) > v);
            return true;
        };
        return coord(p.x, c.x) && coord(p.y, c.y) && coord(p.z, c.z);
    }
    static unsigned bucket(Cell c, unsigned count) {
        return (unsigned(c.x) * 73856093u ^ unsigned(c.y) * 19349663u ^ unsigned(c.z) * 83492791u) % count;
    }
    unsigned& list(const SpatialBounds& bounds, unsigned count) {
        Cell lo, hi;
        if (!cell(bounds.min, lo) || !cell(bounds.max, hi) || hi.x - lo.x > 1 || hi.y - lo.y > 1 || hi.z - lo.z > 1)
            return large;
        if (hi.x != lo.x) margin.x = 1;
        if (hi.y != lo.y) margin.y = 1;
        if (hi.z != lo.z) margin.z = 1;
        return grid[bucket(lo, count)];
    }
    void link(unsigned slot, unsigned count) {
        auto& head = list(entries[slot].bounds, count);
        if (dense) {
            lookup[count + slot] = none;
            if (head != none) lookup[count + head] = slot;
        }
        entries[slot].next = head;
        head = slot;
    }
    unsigned& address(unsigned index) {
        if (dense) return lookup[index];
        unsigned pos = index * 2654435761u % (size * 2);
        while (lookup[pos] != none && entries[lookup[pos]].index != index) {
            if (++pos == size * 2) pos = 0;
        }
        return lookup[pos];
    }
    bool update(unsigned index, SpatialBounds bounds, const unsigned* layer) {
        if (!size || fixed == size || !bounds.valid() || (dense && index >= size)) return false;
        unsigned slot = address(index);
        if (slot == none || slot < fixed) return false;
        auto& entry = entries[slot];
        if (dense) {
            // Scene keys are consecutive. The second half of lookup holds
            // backlinks, so even a grid with all bodies in one cell is bounded.
            const unsigned previous = lookup[size + slot];
            (previous == none ? list(entry.bounds, size) : entries[previous].next) = entry.next;
            if (entry.next != none) lookup[size + entry.next] = previous;
        } else {
            auto* previous = &list(entry.bounds, size);
            while (*previous != slot)
                previous = &entries[*previous].next;
            *previous = entry.next;
        }
        entry.bounds = bounds;
        if (layer) entry.layer = *layer;
        link(slot, size);
        return true;
    }

    template <class Test> bool visitGrid(const SpatialBounds& box, Test& test) const {
        if (fixed == size) return false;
        Cell lo, hi;
        if (cell(box.min, lo) && cell(box.max, hi)) {
            lo.x -= margin.x;
            lo.y -= margin.y;
            lo.z -= margin.z;
            float volume = float(hi.x - lo.x + 1) * float(hi.y - lo.y + 1) * float(hi.z - lo.z + 1);
            if (volume < float(size - fixed)) {
                for (int z = lo.z; z <= hi.z; ++z)
                    for (int y = lo.y; y <= hi.y; ++y)
                        for (int x = lo.x; x <= hi.x; ++x) {
                            Cell at{x, y, z};
                            for (auto i = grid[bucket(at, size)]; i != none; i = entries[i].next) {
                                Cell actual;
                                if (cell(entries[i].bounds.min, actual) && actual == at && test(entries[i]))
                                    return true;
                            }
                        }
                for (auto i = large; i != none; i = entries[i].next)
                    if (test(entries[i])) return true;
                return false;
            }
        }
        // Very large queries are cheaper and safer as a single bounded scan.
        for (unsigned i = fixed; i < size; ++i)
            if (test(entries[i])) return true;
        return false;
    }
};
} // namespace spatial

class SpatialView {
    const spatial::Data* data_;
    template <unsigned> friend class SpatialStorage;
    friend class DynamicSpatialStorage;
    friend class SpatialIndex;
    explicit SpatialView(const spatial::Data* data) : data_(data) {}

  public:
    unsigned size() const { return data_ ? data_->size : 0; }
    bool empty() const { return size() == 0; }
    template <class Accept, class Visit>
    bool queryIf(const SpatialBounds& area, Accept&& accept, Visit&& visit, unsigned mask = ~0u) const {
        if (!data_) return false;
        const auto& d = *data_;
        if (!mask || !d.size || !area.valid()) return false;
        auto test = [&](const spatial::Entry& item) {
            if (!(item.layer & mask) || !area.intersects(item.bounds) || !accept(item.bounds)) return false;
            if constexpr (std::is_same_v<std::remove_cvref_t<decltype(visit(item.index))>, bool>)
                return visit(item.index);
            else {
                (void)visit(item.index);
                return false;
            }
        };
        // Escape links replace both recursion and a traversal stack.
        for (unsigned n = 0; n < d.branches;) {
            const auto& node = d.nodes[n++];
            if (!(node.layers & mask) || !area.intersects(node.bounds) || !accept(node.bounds)) {
                n = node.escape;
                continue;
            }
            if (node.escape == n)
                for (unsigned i = node.first; i < node.end; ++i)
                    if (test(d.entries[i])) return true;
        }
        return d.visitGrid(area, test);
    }
    bool query(const SpatialBounds& area, auto&& visit, unsigned mask = ~0u) const {
        return queryIf(area, [](const SpatialBounds&) { return true; }, visit, mask);
    }
};

template <unsigned Capacity> class SpatialStorage {
    static_assert(Capacity > 0 && Capacity <= ~0u / 2);
    spatial::Entry items_[Capacity];
    spatial::Node nodes_[Capacity / 2 + 1];
    unsigned grid_[Capacity], map_[Capacity * 2];
    spatial::Data data_{items_, nodes_, grid_, map_};
    friend class SpatialIndex;
    spatial::Data& data() { return data_; }

  public:
    SpatialView view() const { return SpatialView(&data_); }
    SpatialStorage() = default;
    SpatialStorage(const SpatialStorage&) = delete;
    SpatialStorage& operator=(const SpatialStorage&) = delete;
};

#if !ALPHA_PS1
class DynamicSpatialStorage {
    struct Storage {
        std::vector<spatial::Entry> items;
        std::vector<spatial::Node> nodes;
        std::vector<unsigned> grid, lookup;
        spatial::Data index;
        void bind() {
            index.entries = items;
            index.nodes = nodes;
            index.grid = grid;
            index.lookup = lookup;
        }
    };
    // Views remain valid when the owner is moved, e.g. on vector growth.
    std::unique_ptr<Storage> storage_;
    Storage& get() {
        if (!storage_) storage_ = std::make_unique<Storage>();
        return *storage_;
    }
    friend class SpatialIndex;
    spatial::Data& data() { return get().index; }

  public:
    DynamicSpatialStorage() = default;
    DynamicSpatialStorage(DynamicSpatialStorage&&) noexcept = default;
    DynamicSpatialStorage& operator=(DynamicSpatialStorage&&) noexcept = default;
    DynamicSpatialStorage(const DynamicSpatialStorage& other) { *this = other; }
    DynamicSpatialStorage& operator=(const DynamicSpatialStorage& other) {
        if (this != &other) {
            if (other.storage_) {
                auto& target = get();
                const auto next = target.index.generation + 1;
                target = *other.storage_;
                target.bind();
                target.index.generation = next;
            } else if (storage_)
                resize(0);
        }
        return *this;
    }
    SpatialView view() const { return SpatialView(storage_ ? &storage_->index : nullptr); }
    bool resize(std::size_t count, bool dynamic = true) {
        auto& s = get();
        s.index.clear();
        if (count > ~0u / 2) return false;
        s.items.resize(count);
        s.nodes.resize(count / 2 + 1);
        s.grid.resize(dynamic ? count : 0);
        s.lookup.resize(dynamic ? count * 2 : 0);
        s.bind();
        return true;
    }
    bool resizeStatic(std::size_t count) { return resize(count, false); }
};
#endif

// A handle to caller-owned storage. No query scratch, allocation or mutation.
// Do not resize, rebuild or modify the index from inside a visitor.
class SpatialIndex {
    spatial::Data* data_;
    friend class spatial::SceneBuild;

  public:
    template <unsigned N> explicit SpatialIndex(SpatialStorage<N>& owner) : data_(&owner.data()) {}
#if !ALPHA_PS1
    explicit SpatialIndex(DynamicSpatialStorage& owner) : data_(&owner.data()) {}
#endif
    SpatialView view() const { return SpatialView(data_); }
    unsigned generation() const { return data_->generation; }
    unsigned size() const { return data_->size; }
    bool empty() const { return size() == 0; }
    void clear() { data_->clear(); }
    bool build(unsigned count, auto&& itemAt, float cellSize = 4) {
        auto& d = *data_;
        clear();
        if (count > d.entries.size() || !(cellSize > 0 && std::isfinite(cellSize))) return false;
        d.scale = 1.f / cellSize;
        if (!(d.scale > 0 && std::isfinite(d.scale))) return false;
        unsigned fixed = 0, moving = count;
        bool ordered = true;
        for (unsigned i = 0; i < count; ++i) {
            SpatialItem item = itemAt(i);
            if (!item.bounds.valid()) return false;
            if (d.lookup.empty() && item.dynamic) return false;
            if (d.lookup.empty() && i && d.entries[i - 1].index >= item.index) ordered = false;
            d.entries[item.dynamic ? --moving : fixed++] = {item.bounds, item.index, item.layer, spatial::none};
        }
        if (!ordered) {
            std::sort(d.entries.begin(), d.entries.begin() + count,
                      [](const auto& a, const auto& b) { return a.index < b.index; });
            for (unsigned i = 1; i < count; ++i)
                if (d.entries[i - 1].index == d.entries[i].index) return false;
        }
        d.size = count;
        d.fixed = fixed;
        if (fixed) d.partition(0, fixed);
        if (d.lookup.empty()) return true;
        std::fill_n(d.grid.begin(), count, spatial::none);
        std::fill_n(d.lookup.begin(), count * 2, spatial::none);
        for (unsigned i = 0; i < count; ++i) {
            auto& slot = d.address(d.entries[i].index);
            if (slot != spatial::none) {
                clear();
                return false;
            }
            slot = i;
            if (i >= fixed) d.link(i, count);
        }
        return true;
    }
    bool build(std::span<const SpatialItem> objects, float cellSize = 4) {
        if (objects.size() > ~0u / 2) {
            clear();
            return false;
        }
        return build(unsigned(objects.size()), [&](unsigned i) { return objects[i]; }, cellSize);
    }
    bool update(unsigned index, SpatialBounds bounds) { return data_->update(index, bounds, nullptr); }
    bool update(unsigned index, SpatialBounds bounds, unsigned layer) { return data_->update(index, bounds, &layer); }

    bool queryIf(const SpatialBounds& area, auto&& accept, auto&& visit, unsigned mask = ~0u) const {
        return view().queryIf(area, accept, visit, mask);
    }
    bool query(const SpatialBounds& area, auto&& visit, unsigned mask = ~0u) const {
        return view().query(area, visit, mask);
    }
};
} // namespace Alpha::Engine
