#pragma once

#if !ALPHA_PS1 && !ALPHA_MEGADRIVE
#include <Alpha/Engine/GameObject.hpp>
#include <Alpha/Engine/NetworkComponents.hpp>
#include <Alpha/Engine/NetworkFields.hpp>
#include <algorithm>
#include <bit>
#include <cstring>
#include <iterator>
#include <utility>
#include <vector>

namespace Alpha::Engine::Net {

// Every live node has a unique NetworkIdentity. These links use network IDs,
// never local ECS handles. The source ID identifies local scripts and assets.
struct NetworkReplica {
    static constexpr auto type = "Alpha.NetworkReplica.v2";
    unsigned prefabId{}, sourceId{}, rootId{}, parentId{};
    bool operator==(const NetworkReplica&) const = default;
};

namespace scene_fields {
// The wire format is little endian, with no padding. Reject invalid bools
// and non-finite numbers before forming a C++ value, even under fast-math.
struct Scalar {
    enum class Kind : unsigned char { Boolean = 1, Floating, Signed, Unsigned, Vector };
    unsigned char width;
    Kind kind;
    template<NetworkScalar T> static consteval Scalar of() {
        return {sizeof(T), std::same_as<T, bool> ? Kind::Boolean :
                           std::floating_point<T> ? Kind::Floating :
                           std::is_signed_v<T> ? Kind::Signed : Kind::Unsigned};
    }
    static bool finite32(const unsigned char* bytes) {
        return (bytes[3] & 0x7f) != 0x7f || !(bytes[2] & 0x80);
    }
    bool valid(const unsigned char* bytes) const {
        if (kind == Kind::Boolean) return *bytes <= 1;
        if (kind == Kind::Vector) return finite32(bytes) && finite32(bytes + 4) && finite32(bytes + 8);
        if (kind != Kind::Floating) return true;
        if (width == 4) return finite32(bytes);
        return (bytes[7] & 0x7f) != 0x7f || (bytes[6] & 0xf0) != 0xf0;
    }
    void copy(void* to, const void* from) const {
        if constexpr (std::endian::native == std::endian::little) {
            switch (width) {
                case 1: std::memcpy(to, from, 1); break;
                case 2: std::memcpy(to, from, 2); break;
                case 4: std::memcpy(to, from, 4); break;
                case 8: std::memcpy(to, from, 8); break;
                case 12: std::memcpy(to, from, 12); break;
            }
        } else if (kind == Kind::Vector) {
            for (unsigned i = 0; i < 12; i += 4)
                of<float>().copy(static_cast<unsigned char*>(to) + i, static_cast<const unsigned char*>(from) + i);
        } else {
            std::reverse_copy(static_cast<const unsigned char*>(from),
                              static_cast<const unsigned char*>(from) + width, static_cast<unsigned char*>(to));
        }
    }
};

using Component = void* (*)(GameObject&);
using Member = void* (*)(void*);
struct Field {
    Member locate;
    Scalar scalar;
};
struct Symbol {
    std::string name;
    Component component;
    Field field;
};
using ObjectId = decltype(std::declval<GameObject&>().id());
using Clone = Status (*)(const GameObject&, GameObject&);
template<class Runtime>
concept ReplicaRuntime = requires(Runtime& runtime, ObjectId id) {
    { runtime.createObject("Replica") } -> std::same_as<Result<GameObject*>>;
    { runtime.destroyObject(id) } -> std::same_as<Status>;
    { runtime.findObject(id) } -> std::same_as<GameObject*>;
};

template<class T> constexpr bool metadata =
    std::same_as<T, NetworkIdentity> || std::same_as<T, NetworkTransform> ||
    std::same_as<T, NetworkAnimator> || std::same_as<T, NetworkPrefab> ||
    std::same_as<T, NetworkPrediction> || std::same_as<T, NetworkSession> ||
    std::same_as<T, NetworkReplica> || std::same_as<T, Transform>;

template<class T> Status clone(const GameObject& prototype, GameObject& instance) {
    const auto* initial = prototype.getComponent<T>();
    if (!initial) return fail("Network prefab component removed");
    auto added = instance.addComponent<T>(*initial);
    if (!added) return fail(std::move(added).error());
    if constexpr (requires { (*added)->onSceneCreate(instance); })
        (*added)->onSceneCreate(instance);
    return {};
}

struct NoReplicaHooks {};

// Emit each rooted tree in parent-first order, sorting siblings by the
// template ID. No recursion, including for malformed authored cycles.
struct ReplicaLayout {
    struct Link { unsigned binding, parent, root; };
    std::vector<Link> order;

    Status build(auto& bindings) {
        std::vector<std::vector<unsigned>> children;
        unsigned descendants{};
        for (unsigned i = 0; i < bindings.size(); ++i) {
            const auto& node = bindings[i];
            if (!node.parent) continue;
            auto at = std::ranges::lower_bound(bindings, node.parent, {}, [](auto& b) { return b.networkId; });
            if (at == bindings.end() || at->networkId != node.parent || (!at->capacity && !at->parent))
                return fail("Replica child requires a prefab parent");
            if (children.empty()) children.resize(bindings.size());
            children[at - bindings.begin()].push_back(i);
            ++descendants;
        }
        for (unsigned i = 0; i < bindings.size(); ++i) {
            const auto capacity = bindings[i].capacity;
            if (!capacity || bindings[i].parent) continue;
            const auto root = unsigned(order.size());
            order.push_back({i, root, root});
            if (children.empty()) continue;
            for (unsigned n = root; n < order.size(); ++n) {
                for (unsigned child : children[order[n].binding]) {
                    bindings[child].capacity = capacity;
                    order.push_back({child, n, root});
                    --descendants;
                }
            }
        }
        if (descendants) return fail("Cyclic replica hierarchy");
        return {};
    }
};

// A bounded set of slots per prefab keeps the snapshot layout stable through
// births and deaths. Empty slots have an all-zero image, so late join and
// recovery after packet loss use the same path as a normal snapshot.
class Replicas {
    static_assert(sizeof(unsigned) == 4);
    struct Access {
        Component component;
        Field field;
    };
    struct Node {
        unsigned id, source, first, end, payload;
        // Only roots store a nonzero exclusive end of the parent-first tree.
        unsigned parent, root, treeEnd;
        ObjectId prototype;
        std::vector<Clone> clones;
        std::vector<Access> fields{};

        bool visit(GameObject& object, auto operation) const {
            Component last{};
            void* instance{};
            for (const auto& access : fields) {
                if (access.component != last) {
                    last = access.component;
                    instance = last(object);
                    if (!instance) return false;
                }
                if (!operation(access.field.scalar, access.field.locate(instance))) return false;
            }
            return true;
        }
    };
    struct Slot {
        ObjectId object{}, staged{};
        unsigned id{}, incoming{};
    };
    std::vector<unsigned> reserved_;
    std::vector<Node> nodes_;
    std::vector<Slot> slots_;
    std::vector<void*> destinations_;
    std::uint64_t version_{};
    unsigned stride_{};

    // Every node reserves the same number of slots as its root. Within a
    // tree, object IDs differ only in the slot bits. A single generation
    // therefore names the complete tree, even across a missed deletion.
    unsigned index(unsigned id) const { return id & (stride_ - 1); }
    bool allowed(unsigned id, unsigned slot) const {
        return id >= stride_ && index(id) == slot && !std::ranges::binary_search(reserved_, id);
    }
    bool available(const Node& root, unsigned id) const {
        for (unsigned n = root.root; n < root.treeEnd; ++n)
            if (std::ranges::binary_search(reserved_, id + (nodes_[n].first - root.first))) return false;
        return true;
    }
    const Node& nodeAt(unsigned slot) const {
        return *std::prev(std::ranges::upper_bound(nodes_, slot, {}, &Node::first));
    }
    const Slot* lookup(unsigned id) const {
        unsigned i = index(id);
        return i < slots_.size() && slots_[i].id == id && slots_[i].object ? &slots_[i] : nullptr;
    }
    NetworkReplica marker(const Node& node, unsigned id) const {
        unsigned root = nodes_[node.root].first;
        return {node.id, node.source, id - (node.first - root),
                node.first == root ? 0u : id - (node.first - nodes_[node.parent].first)};
    }
    bool matches(const GameObject& actor, const Node& node, unsigned id) const {
        const auto* identity = actor.getComponent<NetworkIdentity>();
        const auto* replica = actor.getComponent<NetworkReplica>();
        return identity && identity->networkId == id && replica && *replica == marker(node, id);
    }
    static Status remove(auto& runtime, ObjectId& id, auto& hooks) {
        if (!id) return {};
        if (auto* actor = runtime.findObject(id)) {
            if constexpr (requires { hooks.removing(*actor); }) hooks.removing(*actor);
            if (auto status = runtime.destroyObject(id); !status) return status;
        }
        id = {};
        return {};
    }
    static Status initialize(GameObject& actor, GameObject& model, const Node& node,
                             unsigned id, NetworkReplica metadata) {
        actor.transform() = model.transform();
        if (auto s = actor.addComponent(NetworkIdentity{id, {}}); !s) return fail(std::move(s).error());
        if (auto s = actor.addComponent(metadata); !s) return fail(std::move(s).error());
        for (auto copy : node.clones)
            if (auto s = copy(model, actor); !s) return s;
        return {};
    }
    Status build(auto& runtime, const Node& root, unsigned offset, unsigned id, auto& hooks) {
        for (unsigned n = root.root; n < root.treeEnd; ++n) {
            const auto& node = nodes_[n];
            auto& slot = slots_[node.first + offset];
            auto* model = runtime.findObject(node.prototype);
            if (!model) return fail("Network prefab no longer exists");
            auto created = runtime.createObject("Replica");
            if (!created) return fail(std::move(created).error());
            GameObject& actor = **created;
            slot.incoming = id + (node.first - root.first);
            if (auto s = initialize(actor, *model, node, slot.incoming, marker(node, slot.incoming)); !s) {
                // No scene hook has run yet. Never pass a half-built object
                // without NetworkReplica metadata to the removal hook.
                if (auto cleanup = runtime.destroyObject(actor.id()); !cleanup) return cleanup;
                return s;
            }
            slot.staged = actor.id();
            if constexpr (requires { hooks.created(actor, static_cast<GameObject*>(nullptr)); }) {
                auto* parent = n == root.root ? nullptr : runtime.findObject(slots_[nodes_[node.parent].first + offset].staged);
                if (n != root.root && !parent) return fail("Missing staged replica parent");
                if (auto s = hooks.created(actor, parent); !s) return s;
            }
        }
        return {};
    }
    Status retire(auto& runtime, const Node& root, unsigned offset, auto& hooks, ObjectId Slot::*member) {
        for (unsigned n = root.treeEnd; n > root.root; --n)
            if (auto s = remove(runtime, slots_[nodes_[n - 1].first + offset].*member, hooks); !s) return s;
        return {};
    }
    static void publish(Slot& slot) {
        slot.object = std::exchange(slot.staged, 0);
        slot.id = slot.incoming;
    }

public:
    explicit Replicas(auto& bindings, const ReplicaLayout& layout) {
        unsigned count{}, destinations{};
        reserved_.reserve(bindings.size());
        for (const auto& binding : bindings) {
            reserved_.push_back(binding.networkId);
            count += binding.capacity;
            destinations += binding.capacity * unsigned(binding.symbols.size());
        }
        slots_.resize(count);
        stride_ = std::bit_ceil(count);
        destinations_.resize(destinations);
        nodes_.reserve(layout.order.size());
        unsigned first{};
        for (const auto& link : layout.order) {
            auto& binding = bindings[link.binding];
            auto& node = nodes_.emplace_back(binding.networkId, binding.sourceId, first, first + binding.capacity,
                binding.payload, link.parent, link.root, 0u, binding.objectId, std::move(binding.clones));
            nodes_[link.root].treeEnd = unsigned(nodes_.size());
            for (const auto& symbol : binding.symbols)
                node.fields.push_back({symbol.component, symbol.field});
            first = node.end;
        }
    }
    std::uint64_t version() const { return version_; }
    void each(auto& visit) const {
        for (const auto& node : nodes_)
            for (unsigned i = node.first; i < node.end; ++i)
                if (const auto& slot = slots_[i]; slot.object) visit(node.id, slot.id, slot.object);
    }
    Result<GameObject*> spawn(auto& runtime, unsigned prefabId, auto& hooks) {
        auto root = std::ranges::find(nodes_, prefabId, &Node::id);
        if (root == nodes_.end() || !root->treeEnd) return fail("Unknown network prefab root");
        for (unsigned i = root->first; i < root->end; ++i) {
            auto& slot = slots_[i];
            if (slot.object && runtime.findObject(slot.object)) continue;
            unsigned id = slot.id ? slot.id : i;
            do {
                if (id > ~0u - stride_) return fail("Network replica generation exhausted");
                id += stride_;
            } while (!available(*root, id));
            const unsigned offset = i - root->first;
            if (slot.object)
                if (auto s = retire(runtime, *root, offset, hooks, &Slot::object); !s) return fail(std::move(s).error());
            if (auto s = build(runtime, *root, offset, id, hooks); !s) {
                if (auto cleanup = retire(runtime, *root, offset, hooks, &Slot::staged); !cleanup)
                    return fail(std::move(cleanup).error());
                return fail(std::move(s).error());
            }
            for (unsigned n = root->root; n < root->treeEnd; ++n) publish(slots_[nodes_[n].first + offset]);
            ++version_;
            return runtime.findObject(slot.object);
        }
        return fail("Network prefab capacity exhausted");
    }
    Status bind(GameObject& actor) {
        auto* identity = actor.getComponent<NetworkIdentity>();
        if (!identity || !actor.id() || actor.getComponent<NetworkPrefab>()) return fail("Invalid saved network replica");
        const unsigned id = identity->networkId, i = index(id);
        if (i >= slots_.size() || !allowed(id, i) || slots_[i].object) return fail("Invalid saved replica slot");
        const auto& node = nodeAt(i);
        if (!matches(actor, node, id) || !node.visit(actor, [](Scalar, void*) { return true; }))
            return fail("Saved replica does not match the prefab");
        slots_[i] = {.object = actor.id(), .id = id};
        ++version_;
        return {};
    }
    // Restored handles can arrive in any order. Resolve hooks parent-first
    // only after validating completeness of every saved tree.
    Status finishRestore(auto& runtime, auto& hooks) {
        for (const auto& node : nodes_) {
            const auto& root = nodes_[node.root];
            for (unsigned i = node.first; i < node.end; ++i) {
                const auto& slot = slots_[i];
                const auto& top = slots_[root.first + (i - node.first)];
                if (bool(slot.object) != bool(top.object) ||
                    (slot.object && (slot.id != top.id + (node.first - root.first) || !runtime.findObject(slot.object))))
                    return fail("Incomplete saved network replica hierarchy");
            }
        }
        if constexpr (requires(GameObject& object, GameObject* parent) { hooks.restored(object, parent); }) {
            // Restored ECS objects are caller-owned. On failure, undo only
            // the scene attachments we attempted, starting with the child.
            auto rollback = [&](unsigned end) {
                if constexpr (requires(GameObject& object) { hooks.removing(object); }) {
                    while (end) {
                        const auto& slot = slots_[--end];
                        if (slot.object)
                            if (auto* actor = runtime.findObject(slot.object)) hooks.removing(*actor);
                    }
                }
            };
            for (const auto& node : nodes_) {
                for (unsigned i = node.first; i < node.end; ++i) {
                    const auto& slot = slots_[i];
                    if (!slot.object) continue;
                    auto* actor = runtime.findObject(slot.object);
                    auto* parent = node.treeEnd ? nullptr : runtime.findObject(slots_[nodes_[node.parent].first + (i - node.first)].object);
                    if (!actor || (!node.treeEnd && !parent)) {
                        rollback(i);
                        return fail("Missing restored replica");
                    }
                    if (auto s = hooks.restored(*actor, parent); !s) {
                        rollback(i + 1);
                        return s;
                    }
                }
            }
        }
        return {};
    }
    GameObject* find(auto& runtime, unsigned id) const {
        auto* slot = lookup(id);
        return slot ? runtime.findObject(slot->object) : nullptr;
    }
    GameObject* find(auto& runtime, unsigned id, unsigned templateId) const {
        if (!lookup(id)) return nullptr;
        const auto& member = nodeAt(index(id));
        const auto& root = nodes_[member.root];
        for (unsigned n = root.root; n < root.treeEnd; ++n) {
            if (nodes_[n].id != templateId) continue;
            const unsigned i = nodes_[n].first + (index(id) - member.first);
            return find(runtime, (id & ~(stride_ - 1)) | i);
        }
        return nullptr;
    }
    Status despawn(auto& runtime, unsigned id, auto& hooks) {
        if (!lookup(id)) return fail("Unknown replica ID");
        const auto& node = nodeAt(index(id));
        if (auto s = retire(runtime, nodes_[node.root], index(id) - node.first, hooks, &Slot::object); !s) return s;
        ++version_;
        return {};
    }
    Status clear(auto& runtime, auto& hooks) {
        for (auto it = slots_.rbegin(); it != slots_.rend(); ++it) {
            if (!it->object) continue;
            if (auto s = remove(runtime, it->object, hooks); !s) return s;
            ++version_;
        }
        return {};
    }

    Status capture(auto& runtime, unsigned char* cursor) const {
        for (const auto& node : nodes_) {
            for (unsigned i = node.first; i < node.end; ++i) {
                const auto& slot = slots_[i];
                if (!slot.object && node.treeEnd) {
                    const unsigned start = i;
                    while (i + 1 < node.end && !slots_[i + 1].object) ++i;
                    const auto bytes = (i + 1 - start) * (4 + node.payload);
                    std::memset(cursor, 0, bytes);
                    cursor += bytes;
                    continue;
                }
                auto* actor = slot.object ? runtime.findObject(slot.object) : nullptr;
                if (!node.treeEnd) {
                    const auto& root = nodes_[node.root];
                    const auto& top = slots_[root.first + (i - node.first)];
                    if (bool(actor) != bool(top.object) || (actor && slot.id != top.id + (node.first - root.first)))
                        return fail("Incomplete replica tree");
                } else if (!actor && slot.object && node.treeEnd != node.root + 1) {
                    return fail("Missing replica root");
                }
                if (!actor) {
                    std::memset(cursor, 0, 4 + node.payload);
                    cursor += 4 + node.payload;
                    continue;
                }
                Scalar::of<unsigned>().copy(cursor, &slot.id);
                cursor += 4;
                if (!matches(*actor, node, slot.id) || !node.visit(*actor, [&](Scalar scalar, void* value) {
                        scalar.copy(cursor, value);
                        bool valid = scalar.valid(cursor);
                        cursor += scalar.width;
                        return valid;
                    })) return fail("Missing or invalid network replica component");
            }
        }
        return {};
    }
    bool validate(const unsigned char* cursor) {
        for (const auto& node : nodes_) {
            for (unsigned i = node.first; i < node.end; ++i) {
                auto& slot = slots_[i];
                Scalar::of<unsigned>().copy(&slot.incoming, cursor);
                cursor += 4;
                if (!node.treeEnd) {
                    const auto& root = nodes_[node.root];
                    const auto top = slots_[root.first + (i - node.first)].incoming;
                    if (slot.incoming != (top ? top + (node.first - root.first) : 0)) return false;
                }
                if (!slot.incoming) {
                    // Even inactive slots must have a canonical all-zero payload.
                    static constexpr unsigned char zeros[64]{};
                    if (node.payload <= sizeof zeros) {
                        if (std::memcmp(cursor, zeros, node.payload)) return false;
                        cursor += node.payload;
                    } else {
                        for (unsigned j = 0; j < node.payload; ++j)
                            if (*cursor++) return false;
                    }
                    continue;
                }
                if (slot.id != slot.incoming && !allowed(slot.incoming, i)) return false;
                for (const auto& item : node.fields) {
                    if (!item.field.scalar.valid(cursor)) return false;
                    cursor += item.field.scalar.width;
                }
            }
        }
        return true;
    }
    // Stage entire trees before resolving ECS addresses. A rejected packet,
    // hook failure or allocation error leaves the previous generation live.
    Status stage(auto& runtime, auto& hooks) {
        for (const auto& root : nodes_) {
            if (!root.treeEnd) continue;
            for (unsigned i = root.first; i < root.end; ++i) {
                const auto& slot = slots_[i];
                if (!slot.incoming) continue;
                const unsigned offset = i - root.first;
                bool intact = slot.incoming == slot.id;
                for (unsigned n = root.root; intact && n < root.treeEnd; ++n) {
                    const auto& part = slots_[nodes_[n].first + offset];
                    intact = part.id == part.incoming && part.object && runtime.findObject(part.object);
                }
                if (!intact)
                    if (auto s = build(runtime, root, offset, slot.incoming, hooks); !s) return s;
            }
        }
        unsigned destination{};
        for (const auto& node : nodes_) {
            for (unsigned i = node.first; i < node.end; ++i) {
                auto& slot = slots_[i];
                if (!slot.incoming) continue;
                auto* actor = runtime.findObject(slot.staged ? slot.staged : slot.object);
                if (!actor || !matches(*actor, node, slot.incoming) ||
                    !node.visit(*actor, [&](Scalar, void* member) {
                        destinations_[destination++] = member;
                        return true;
                    })) return fail("Missing network replica component");
            }
        }
        return {};
    }
    Status discard(auto& runtime, auto& hooks) {
        for (auto it = slots_.rbegin(); it != slots_.rend(); ++it)
            if (auto s = remove(runtime, it->staged, hooks); !s) return s;
        return {};
    }
    Status commit(auto& runtime, const unsigned char* cursor, auto& hooks) {
        unsigned destination{};
        for (const auto& node : nodes_) {
            for (unsigned i = node.first; i < node.end; ++i) {
                cursor += 4;
                if (!slots_[i].incoming) {
                    cursor += node.payload;
                    continue;
                }
                for (const auto& item : node.fields) {
                    item.field.scalar.copy(destinations_[destination++], cursor);
                    cursor += item.field.scalar.width;
                }
            }
        }
        // Retire children first. All ECS addresses consumed before retirement.
        for (auto it = slots_.rbegin(); it != slots_.rend(); ++it) {
            auto& slot = *it;
            if (!slot.staged && (slot.incoming || !slot.object)) continue;
            if (auto s = remove(runtime, slot.object, hooks); !s) return s;
            if (slot.staged) publish(slot);
            ++version_;
        }
        return {};
    }
};
}
}
#endif
