#include <Alpha/Engine/FixedGraph.hpp>
#include <Alpha/Engine/FixedResources.hpp>
#include <memory_resource>

using namespace Alpha::Engine;

namespace {
struct Node {
    static constexpr auto type = "world.node.v1";
    int id{};
    Node* next{};
    const Node* link{};
};
struct Inventory {
    std::string title;
    std::vector<std::vector<int>> rows;
    std::vector<bool> flags;
    bool operator==(const Inventory&) const = default;
};
struct Other { int x; };
struct Mixed { Node* one; Other* two; };
struct Part { int number; int* address; };

void reseal(unsigned char* data, unsigned size) {
    fixed_detail::write(data + 12, fixed_detail::checksum(data + 16, size - 16));
}
}

int archiveProbe() {
    alignas(16) unsigned char data[512]{};
    GameArena arena(data + 1, 63);
    auto first = arena.allocate(16, 16);
    if (!first || *first != data + 16 || arena.used() != 31 || arena.available() != 32) return 1;
    if (arena.allocate(1, 3) || arena.allocate(~0u) || arena.rewind(32)) return 2;
    auto value = arena.emplace<int>(42);
    if (!value || **value != 42 || !arena.rewind(31) || arena.peak() != 35) return 3;
    arena.reset();
    if (arena.available() != 63 || arena.peak() != 35) return 4;

    Node a{17}, b{23};
    a.next = &b;
    a.link = &b;
    b.next = &a;
    if (saveFixed(data, sizeof(data), a)) return 5;
    FixedGraph<4, 256> graph;
    auto size = graph.save(data, sizeof(data), a);
    if (!size || *size != 48 || graph.save(data, 3, a)) return 6;
    auto copy = graph.restore<Node>(data, *size);
    if (!copy || *copy == &a || (*copy)->id != 17 || !(*copy)->next || (*copy)->next != (*copy)->link ||
        (*copy)->next->next != *copy || (*copy)->next->id != 23 || (*copy)->next->link) return 7;
    if (graph.restore<Other>(data, *size) || graph.restore<Node>(data, *size - 1)) return 8;
    FixedGraph<1, 128> tiny;
    if (tiny.restore<Node>(data, *size) || tiny.used() || tiny.save(data, sizeof(data), a)) return 9;
    FixedGraph<4, sizeof(Node)> little;
    if (little.restore<Node>(data, *size) || little.used()) return 10;
    const auto used = graph.used();
    data[24] = 4;
    reseal(data, *size);
    if (graph.restore<Node>(data, *size) || graph.used() != used || (*copy)->next->id != 23) return 11;
    graph.reset();
    if (graph.used()) return 12;
    Other other{7};
    auto mixed = graph.save(data, sizeof(data), Mixed{&a, &other});
    if (!mixed) return 13;
    data[24] = 2;
    reseal(data, *mixed);
    if (graph.restore<Mixed>(data, *mixed) || graph.used()) return 14;
    Part part{5};
    part.address = &part.number;
    if (graph.save(data, sizeof(data), part)) return 15;

    Inventory source{"Health", {{14, 12}, {}, {-6}}, {true, false, true}};
    FixedResources<2, 256> resources;
    auto length = saveFixed(data, sizeof(data), source);
    if (!length || resources.restore<Inventory>("test", data, *length, 5)) return 16;
    auto handle = resources.restore<Inventory>("test", data, *length, 256);
    if (!handle || *resources.get(*handle) != source) return 17;
    resources.get(*handle)->title = "Saved";
    data[*length - 1] = 2;
    reseal(data, *length);
    if (resources.restore<Inventory>("test", data, *length) || resources.get(*handle)->title != "Saved") return 18;
    fixed_detail::write(data + 16, ~0u);
    reseal(data, *length);
    if (resources.restore<Inventory>("test", data, *length) || resources.get(*handle)->title != "Saved") return 19;

    alignas(16) unsigned char pool[128];
    std::pmr::monotonic_buffer_resource memory(pool, sizeof(pool), std::pmr::null_memory_resource());
    std::pmr::vector<int> result(&memory);
    auto bytes = saveFixed(data, sizeof(data), std::vector<int>{3, 5, 9});
    if (!bytes || !loadFixed(data, *bytes, result, 12) || result.size() != 3 || result[1] != 5) return 20;
    return 0;
}

#if !ALPHA_PS1
int main() { return archiveProbe(); }
#endif
