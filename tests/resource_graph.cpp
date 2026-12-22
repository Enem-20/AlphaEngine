#include "Check.hpp"
#include <Alpha/Engine/ResourceManager.hpp>
#include <Alpha/Engine/Runtime.hpp>

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

using namespace Alpha::Engine;

namespace {
struct Item {
    std::string name;
    std::shared_ptr<Item> child;
    std::weak_ptr<Item> parent;
};

struct Inventory {
    std::weak_ptr<Item> selected, expired;
    std::vector<std::shared_ptr<Item>> slots;
    std::unique_ptr<int> gold, missing;
};
static_assert(!std::is_copy_constructible_v<Inventory>);

void smartPointers([[maybe_unused]] const char* format, const std::filesystem::path& path) {
    auto bag = std::make_shared<Item>();
    bag->name = "bag";
    bag->child = std::make_shared<Item>();
    bag->child->name = "key";
    bag->child->parent = bag;
    Inventory input;
    input.selected = bag;
    input.expired = std::make_shared<Item>();
    input.slots = {bag, nullptr, bag, bag->child};
    input.gold = std::make_unique<int>(42);

#if ALPHA_DOCUMENT_FORMATS
    auto out = MUST(deserialize<Inventory>(MUST(serialize(input, format)), format));
#else
    auto out = MUST(deserialize<Inventory>(MUST(serialize(input))));
#endif
    CHECK(out.gold && *out.gold == 42 && out.gold != input.gold && !out.missing);
    CHECK(out.slots.size() == 4 && !out.slots[1] && out.expired.expired());
    const auto& first = out.slots[0];
    const auto& alias = out.slots[2];
    CHECK(first && first != bag && first->name == "bag" && first == alias);
    CHECK(!first.owner_before(alias) && !alias.owner_before(first));
    CHECK(out.selected.lock() == first);
    CHECK(first->child && first->child == out.slots[3] && first->child->name == "key");
    CHECK(first->child->parent.lock() == first);
    first->name = "pack";
    CHECK(alias->name == "pack" && bag->name == "bag");
    out.slots.clear();
    CHECK(out.selected.expired());

    input.selected = bag->child;
    auto reverse = MUST(deserialize<Inventory>(MUST(serialize(input))));
    CHECK(reverse.selected.lock()->parent.lock() == reverse.slots.front());
    input.selected = bag;

    MUST(ResourceManager::saveResource(input, path));
    bag->child->child = bag;
    auto rejected = ResourceManager::saveResource(input, path);
    bag->child->child.reset();
    CHECK_ERROR(rejected);
    auto saved = MUST(ResourceManager::loadResource<Inventory>(path));
    CHECK(saved->gold && *saved->gold == 42 && saved->slots.size() == 4);
    CHECK(saved->slots[0] && saved->selected.lock() == saved->slots[0] && saved->slots[0] == saved->slots[2]);
}

class Binding {
    int& value;
    std::reference_wrapper<const int> view;
    int* observer;
    std::unique_ptr<int> owner;
public:
    Binding(int& v, std::reference_wrapper<const int> r, int* p, std::unique_ptr<int> storage)
        : value(v), view(r), observer(p), owner(std::move(storage)) {}

    void check(int expected) const {
        CHECK(owner && &value == owner.get() && &view.get() == owner.get() && observer == owner.get());
        CHECK(view.get() == expected);
    }
    void increment() { ++value; }
};

void references(const std::filesystem::path& path) {
    auto owner = std::make_unique<int>(17);
    int* ptr = owner.get();
    Binding binding(*ptr, std::cref(*ptr), ptr, std::move(owner));
    MUST(ResourceManager::saveResource(binding, path));
    auto restored = MUST(ResourceManager::loadResource<Binding>(path));
    restored->check(17);
    restored->increment();
    restored->check(18);
    binding.check(17);
}

struct Node {
    int value{};
    Node* self{};
    Node* other{};
};

void checkLinks(const std::shared_ptr<Node>& node, int value) {
    CHECK(node && node->self == node.get() && node->value == 3);
    CHECK(node->other && node->other != node.get() && node->other->value == value);
    CHECK(!node->other->self && node->other->other == node.get());
}

void rawPointers([[maybe_unused]] const char* format, const std::filesystem::path& path) {
    Node source{3}, second{7};
    source.self = &source;
    source.other = &second;
    second.other = &source;
#if ALPHA_DOCUMENT_FORMATS
    auto graph = MUST(deserializeShared<Node>(MUST(serialize(source, format)), format));
#else
    auto graph = MUST(deserializeShared<Node>(MUST(serialize(source))));
#endif
    checkLinks(graph, 7);
    CHECK(graph.get() != &source && graph->other != &second);

    ResourceManager registry;
    MUST(registry.addResource("pair", graph, path));
    graph.reset();
    auto held = MUST(registry.getResource<Node>("pair"));
    checkLinks(held, 7);
    held->other->value = 11;
    MUST(registry.saveAllResources());
    MUST(registry.removeResource<Node>("pair"));
    CHECK_ERROR(registry.getResource<Node>("pair"));
    checkLinks(held, 11);
    auto loaded = MUST(ResourceManager::loadResource<Node>(path));
    checkLinks(loaded, 11);
    CHECK(loaded != held && loaded->other != held->other);
    held.reset();
    checkLinks(loaded, 11);
    CHECK(second.value == 7);
}

struct Root {
    int number{};
    int* field{};
    std::weak_ptr<Root> self;
    Node* target{};
};

void registryAndLifetime(const std::filesystem::path& path) {
    ResourceManager manager;
    {
        auto node = std::make_shared<Root>();
        node->self = node;
        node->number = 23;
        node->field = &node->number;
        Node local{8};
        node->target = &local;
        MUST(manager.addSnapshot("root", node.get(), path));
        MUST(manager.addResource("second", *node));
        local.value = 0;
        node->number = 99;
    }
    auto second = MUST(manager.getResource<Root>("second"));
    CHECK(second->self.lock() == second && *second->field == 23 && second->target->value == 8);
    MUST(manager.saveAllResources());
    auto first = MUST(ResourceManager::loadResource<Root>(path));
    auto held = first->self.lock();
    CHECK(held && held.get() == first.get() && !first.owner_before(held) && !held.owner_before(first));
    first.reset();
    CHECK(held->field == &held->number && held->target->value == 8);
    ++*held->field;
    CHECK(held->number == 24);
    auto weak = held->self;
    held.reset();
    CHECK(weak.expired());
}

void runtimeGraph(const char* module) {
    const auto root = std::filesystem::current_path() / "graph-assets";
    std::error_code ec;
    std::filesystem::create_directories(root, ec);
    CHECK(!ec);
    auto runtime = MUST(Runtime::create({.workers = 2, .assetRoot = root, .headless = true}));
    MUST(runtime.loadModule(module));
    auto resources = runtime.resources();
    std::future<Status> pending;
    {
        Node first{3}, next{7};
        first.self = &first;
        first.other = &next;
        next.other = &first;
        pending = resources.saveAsync("links.asav", first);
        next.value = 9;
        first.self = nullptr;
    }
    MUST(pending.get());
    auto live = MUST(resources.load<Node>("links.asav"));
    checkLinks(live, 7);
    MUST(resources.save("guard.asav", 13));
    auto old = MUST(resources.add("guard.asav", 13));
    CHECK_ERROR(resources.save("guard.asav", *live));
    CHECK_ERROR(resources.saveAsync("guard.asav", *live).get());
    CHECK(resources.get(old) && MUST(resources.load<int>("guard.asav")) == 13);
    CHECK(MUST(loadFile<int>(root / "guard.asav")) == 13);
    MUST(resources.unload("guard.asav"));
    auto cached = MUST(resources.add("guard.asav", *live));
    MUST(resources.saveAsync("guard.asav", *live).get());
    CHECK(!resources.get(cached));
    checkLinks(MUST(loadSharedFile<Node>(root / "guard.asav")), 7);
    checkLinks(MUST(resources.loadAsync<Node>("links.asav").get()), 7);
    CHECK_ERROR(loadFile<Node>(root / "links.asav"));
    checkLinks(MUST(loadSharedFile<Node>(root / "links.asav")), 7);
    MUST(resources.save("self.asav", *live));
    checkLinks(MUST(resources.loadShared<Node>("self.asav")), 7);
    checkLinks(MUST(resources.loadSharedAsync<Node>("self.asav").get()), 7);
    auto bytes = MUST(serialize(*live));
    for (std::size_t n = 0; n < bytes.size(); ++n)
        CHECK_ERROR(deserializeShared<Node>(std::string_view(bytes).substr(0, n)));
    bytes.append("bad");
    CHECK_ERROR(deserializeShared<Node>(bytes));
    const char* text = "Hello";
    CHECK_ERROR(serialize(text));
#if ALPHA_DOCUMENT_FORMATS
    MUST(resources.save("links.cbor", *live));
    checkLinks(MUST(resources.load<Node>("links.cbor")), 7);
    for (auto invalid : {
        R"({"$graph":1,"nodes":[]})",
        R"({"$graph":1,"nodes":[[0,{"value":1,"self":2,"other":0}]]})",
        R"({"$graph":1,"nodes":[[0,{"value":1,"self":1,"other":0}],[1,{}]]})",
        R"({"$graph":1,"nodes":[[0,{"value":1,"self":2147483648,"other":0}]]})",
        R"({"$graph":2,"nodes":[[0,{"value":1,"self":1,"other":0}]]})",
        R"({"$graph":1,"nodes":[[0,{"value":1,"self":2,"other":0}],[3,{"value":0,"self":0,"other":0}]]})"
    }) CHECK_ERROR(deserializeShared<Node>(invalid, "json"));
    using Pair = std::pair<std::unique_ptr<int>, std::unique_ptr<int>>;
    CHECK_ERROR(deserializeShared<Pair>(R"({"$graph":1,"nodes":[[0,[2,2]],[2,7]]})", "json"));
    CHECK_ERROR(deserializeShared<std::reference_wrapper<int>>(R"({"$graph":1,"nodes":[[0,0]]})", "json"));
    using Mixed = std::pair<int*, double*>;
    CHECK_ERROR(deserializeShared<Mixed>(R"({"$graph":1,"nodes":[[0,[2,2]],[1,7]]})", "json"));
    CHECK_ERROR(deserializeShared<std::shared_ptr<Item>>(
        R"({"$graph":1,"nodes":[[0,2],[3,{"name":"x","child":2,"parent":0}]]})", "json"));
#endif
}

struct Detail {
    int price{};
    std::array<int, 3> samples{};
};
struct Part {
    Detail stats;
    std::vector<Detail> children;
    Part* next{};
    std::unique_ptr<int> extra;
};
struct Layout {
    int* nested{};
    int* across{};
    int* array{};
    Detail* vectorItem{};
    std::vector<Part> parts;
    std::unique_ptr<Part> owner;
};

struct Aliases {
    std::shared_ptr<int> price;
    std::weak_ptr<int> observer;
    std::shared_ptr<Part> part;
};

struct RefBeforeOwner {
    int& price;
    std::reference_wrapper<int> sample;
    std::shared_ptr<Part> parent;
};

struct Parent;
struct Child { Parent* parent{}; };
struct Parent {
    const int value;
    std::unique_ptr<Child> child;
};

void subobjects(const std::filesystem::path& path) {
    Layout data;
    data.parts.resize(2);
    data.parts[0].next = &data.parts[1];
    data.parts[1].next = &data.parts[0];
    data.parts[0].extra = std::make_unique<int>(4);
    data.parts[0].stats.price = 44;
    data.parts[0].children.resize(3);
    data.owner = std::make_unique<Part>();
    data.owner->stats.price = 21;
    data.nested = &data.parts[0].stats.price;
    data.across = &data.owner->stats.price;
    data.array = &data.parts[1].stats.samples[2];
    data.vectorItem = &data.parts[0].children[2];
    MUST(saveFile(path, data));
    auto result = MUST(loadSharedFile<Layout>(path));
    CHECK(result->parts[0].next == &result->parts[1] && result->parts[1].next == &result->parts[0]);
    CHECK(result->parts[0].extra && *result->parts[0].extra == 4);
    CHECK(result->nested == &result->parts[0].stats.price && *result->nested == 44);
    CHECK(result->across == &result->owner->stats.price && *result->across == 21);
    CHECK(result->array == &result->parts[1].stats.samples[2]);
    CHECK(result->vectorItem == &result->parts[0].children[2]);
    CHECK_ERROR(loadFile<Layout>(path));

    auto part = std::make_shared<Part>();
    part->stats.price = 17;
    auto price = std::shared_ptr<int>(part, &part->stats.price);
    MUST(saveFile(path, Aliases{price, price, part}));
    auto linked = MUST(loadFile<Aliases>(path));
    CHECK(linked.price.get() == &linked.part->stats.price);
    CHECK(!linked.part.owner_before(linked.price) && !linked.price.owner_before(linked.part));
    CHECK(linked.observer.lock() == linked.price);
    linked.part.reset();
    CHECK(*linked.price == 17);
    linked.price.reset();
    CHECK(linked.observer.expired());

    MUST(saveFile(path, RefBeforeOwner{part->stats.price, part->stats.samples[2], part}));
    auto refs = MUST(loadSharedFile<RefBeforeOwner>(path));
    CHECK(&refs->price == &refs->parent->stats.price && &refs->sample.get() == &refs->parent->stats.samples[2]);

    Parent parent{14, std::make_unique<Child>()};
    parent.child->parent = &parent;
    MUST(saveFile(path, parent));
    auto resumed = MUST(loadSharedFile<Parent>(path));
    CHECK(resumed->value == 14 && resumed->child->parent == resumed.get());

    std::shared_ptr<int> sample(part, &part->stats.samples[0]);
    CHECK_ERROR(serialize(std::pair{price, sample}));
    auto bytes = MUST(serialize(data));
    for (std::size_t n = 0; n < bytes.size(); ++n)
        CHECK_ERROR(deserializeShared<Layout>(std::string_view(bytes).substr(0, n)));
#if ALPHA_DOCUMENT_FORMATS
    using AliasedArray = std::pair<std::array<int, 2>, int*>;
    for (auto invalid : {
        R"({"$graph":1,"nodes":[[0,[[1,2],2]],[4,[1,0,2]]]})",
        R"({"$graph":1,"nodes":[[0,[[1,2],2]],[4,[2,0]]]})",
        R"({"$graph":1,"nodes":[[0,[[1,2],2]],[4,[8,0]]]})",
        R"({"$graph":1,"nodes":[[0,[[1,2],2]],[4,[1,0]]]})",
        R"({"$graph":1,"nodes":[[0,[[1,2],2]],[4,[1]]]})",
        R"({"$graph":1,"nodes":[[0,[[1,2],2]],[4,[0,0,1]]]})"
    }) CHECK_ERROR(deserializeShared<AliasedArray>(invalid, "json"));
#endif
}

void roundTrip(const char* format) {
    const std::filesystem::path path = std::string("resource-graph.") + format;
    smartPointers(format, path);
    references(path);
    rawPointers(format, path);
    registryAndLifetime(path);
    subobjects(path);
}
}

int main(int argc, char** argv) {
    CHECK(argc == 2);
    runtimeGraph(argv[1]);
    roundTrip("asav");
#if ALPHA_DOCUMENT_FORMATS
    roundTrip("json");
    roundTrip("cbor");
#endif
}
