#pragma once

#include <Alpha/Engine/detail/Subobject.hpp>
#include <algorithm>
#include <concepts>
#include <span>
#include <cstdint>
#include <functional>
#include <memory>
#include <typeindex>
#include <unordered_map>
#include <vector>

namespace Alpha::Engine::graph {

enum class Owner : std::uint8_t { root, borrowed, unique, shared, alias };
enum class Link { none, raw, reference, unique, shared, weak };
template<class T> inline constexpr Link link = Link::none;
template<class T> inline constexpr Link link<T*> = Link::raw;
template<class T> inline constexpr Link link<std::reference_wrapper<T>> = Link::reference;
template<class T> inline constexpr Link link<std::shared_ptr<T>> = Link::shared;
template<class T> inline constexpr Link link<std::weak_ptr<T>> = Link::weak;
template<class T> inline constexpr Link link<std::unique_ptr<T>> = Link::unique;

template<class L> auto target(const L& pointer) {
    if constexpr (link<L> == Link::raw) return pointer;
    else if constexpr (link<L> == Link::reference) return std::addressof(pointer.get());
    else if constexpr (link<L> == Link::weak) return pointer.lock().get();
    else return pointer.get();
}
template<class L> using Pointee = std::remove_pointer_t<decltype(target(std::declval<const L&>()))>;

template<class L> consteval void checkLink() {
    using T = Pointee<L>;
    static_assert(std::is_object_v<T> && !std::is_volatile_v<T> && !std::is_array_v<T>,
                  "Save typed objects only. Mark runtime handles [[=Alpha::Engine::transient]]");
    if constexpr (requires { typename L::element_type; })
        static_assert(std::same_as<L, std::shared_ptr<T>> || std::same_as<L, std::weak_ptr<T>> ||
                      std::same_as<L, std::unique_ptr<T>>,
                      "Array pointers have no stored length. Use a vector instead");
}

struct Ownership {
    struct Edges {
        std::vector<Id> children;
        std::size_t visited{};
    };
    Id current{};
    std::unordered_map<Id, Edges> outgoing;
    std::size_t pass{};
    std::size_t budget = 8 * maxNodes;

    Status connect(Id target) {
        if (current == 1) return {};
        if (target == current) return fail("Owning cycle in graph. Use a weak or borrowed link");
        if (outgoing.contains(target)) {
            ++pass;
            std::vector<Id> stack{target};
            while (!stack.empty()) {
                if (!budget) return fail("Ownership graph too complex");
                --budget;
                const auto id = stack.back();
                stack.pop_back();
                if (id == current) return fail("Owning cycle in graph. Use a weak or borrowed link");
                auto found = outgoing.find(id);
                if (found == outgoing.end() || found->second.visited == pass) continue;
                found->second.visited = pass;
                const auto& children = found->second.children;
                stack.insert(stack.end(), children.begin(), children.end());
            }
        }
        outgoing[current].children.push_back(target);
        return {};
    }
};

inline constexpr Id localField = 1u << 31;
template<class T> inline constexpr bool constructed =
#if ALPHA_HAS_STATIC_REFLECTION
    binary::constructRecord<T> || binary::constructElements<T> ||
#endif
    link<T> == Link::reference;

template<class T, class F> void visitFields(T& object, F visit) {
#if ALPHA_HAS_STATIC_REFLECTION
    using U = std::remove_const_t<T>;
    if constexpr (binary::reflected<U>) {
        static constexpr auto fields = binary::reflectedMembers<U>();
        Id index = localField;
        template for (constexpr auto m : fields) {
            using Field = binary::FieldType<m>;
            if constexpr (!std::is_reference_v<Field> && !std::is_const_v<Field>) {
                visit(index, typeid(Field), std::addressof(object.[:m:]));
            }
            ++index;
        }
    }
#else
    (void)object;
    (void)visit;
#endif
}

struct FieldLookup {
    const void* parent{};
    Id (*find)(const void*, const Identity&){};
    template<class T> static FieldLookup of(const T* ptr) {
        return {ptr, [](const void* source, const Identity& key) {
            Id result{};
            visitFields(*static_cast<const T*>(source), [&](Id id, const std::type_info& type, const void* address) {
                if (key.address == address && key.type == type) result = id;
            });
            if constexpr (constructed<T>) {
                if (result) return localField - 1;
            }
            return result;
        }};
    }
};

template<class Payload>
struct Output {
    std::span<const void* const> excluded{};
    struct Entry {
        Payload value{};
        Owner owner = Owner::borrowed;
        bool weak{};
        bool constructing{};
        const void* source{};
        const void* uniqueOwner{};
        void (*scan)(const void*, Path&, const Subobjects::Sink&){};
        Path alias;
        std::shared_ptr<const void> control;
    };
    std::map<std::weak_ptr<const void>, Id, std::owner_less<>> controls;
    bool checkAliases{};
    bool hasSharedAliases{};

    Status finalize() {
        if (!checkAliases && !hasSharedAliases) return {};
        Path path;
        std::size_t budget = 8 * maxNodes;
        for (Id i = 0; i < nodes.size(); ++i) {
            auto& parent = nodes[i];
            if (!parent.alias.empty()) continue;
            path.assign(1, i + 1);
            parent.scan(parent.source, path, [&](const Identity& item, const Path& route) {
                if (!budget) return;
                --budget;
                auto found = ids.find(item);
                if (found == ids.end()) return;
                auto& node = nodes[found->second - 1];
                if (route.size() > node.alias.size()) node.alias = route;
            });
            if (!budget) return fail("Graph has too many addressable fields");
        }
        std::size_t steps = 0;
        bool changed = false;
        for (Id i = 0; i < nodes.size(); ++i) {
            auto& node = nodes[i];
            if (!node.alias.empty()) {
                changed = true;
                if (node.owner == Owner::unique || node.owner == Owner::root)
                    return fail("A subobject cannot have an independent unique owner");
                if ((steps += node.alias.size()) > maxNodes) return fail("Graph routes too large");
                auto& parent = nodes[node.alias.front() - 1];
                if (!parent.alias.empty()) return fail("Invalid nested graph route");
                if (node.owner == Owner::shared || node.weak) {
                    if (parent.owner == Owner::root && !parent.control && node.weak)
                        parent.control = node.control;
                    if (parent.owner == Owner::unique || parent.control.owner_before(node.control) ||
                        node.control.owner_before(parent.control))
                        return fail("An alias must share ownership with its enclosing object");
                    if (node.owner == Owner::shared) {
                        if (parent.owner == Owner::root) return fail("Owning link to graph root");
                        parent.owner = Owner::shared;
                    }
                }
                node.owner = Owner::alias;
            }
        }
        if (hasSharedAliases) {
            for (Id i = 0; i < nodes.size(); ++i) {
                const auto& node = nodes[i];
                if (!node.control) continue;
                auto first = controls.find(node.control);
                if (first == controls.end()) return fail("Missing shared owner");
                auto ownerId = [&](Id id) {
                    const auto& route = nodes[id - 1].alias;
                    return route.empty() ? id : route.front();
                };
                if (ownerId(i + 1) != ownerId(first->second))
                    return fail("Include the common owner of aliased shared_ptrs in the graph");
            }
        }
        if (changed) {
            Ownership check;
            for (auto& [id, edges] : ownership.outgoing) {
                if (!nodes[id - 1].alias.empty()) continue;
                check.current = id;
                for (Id next : edges.children) {
                    const auto& alias = nodes[next - 1].alias;
                    if (auto status = check.connect(alias.empty() ? next : alias.front()); !status)
                        return status;
                }
            }
        }
        return {};
    }
    FieldLookup fields;
    std::vector<Entry> nodes;
    std::unordered_map<Identity, Id, Hash> ids;
    Ownership ownership;
    std::size_t depth{};
    std::size_t remaining = 128u << 20;

    template<Link kind, class T, class Encode>
    Result<Id> visit(const T* object, Encode encode, const void* sourceField = nullptr) {
        if (!object) return Id{};
        const Identity key{object, typeid(T)};
        if constexpr (kind == Link::raw || kind == Link::reference) {
            if (const auto id = fields.find(fields.parent, key)) {
                if (id < localField) return fail("Member link requires a mutable default-constructed record");
                return id;
            }
        }
        const auto [it, fresh] = ids.try_emplace(key, Id(nodes.size() + 1));
        const Id id = it->second;
        if (fresh) {
            if (nodes.size() >= maxNodes || depth >= maxDepth) return fail("Object graph limit exceeded");
            nodes.emplace_back();
        }
        auto& entry = nodes[id - 1];
        if (entry.constructing && ((kind != Link::raw && kind != Link::weak) ||
                                   nodes[ownership.current - 1].constructing))
            return fail("Cycle through a constructor. Provide a default constructor");
        if constexpr (kind == Link::raw || kind == Link::reference) checkAliases = true;
        if constexpr (kind == Link::weak) {
            if (id != 1 && entry.owner == Owner::borrowed) checkAliases = true;
        }
        if constexpr (kind == Link::none) entry.owner = Owner::root;
        if constexpr (kind == Link::unique || kind == Link::shared) {
            constexpr auto owner = kind == Link::unique ? Owner::unique : Owner::shared;
            if (auto status = ownership.connect(id); !status)
                return std::unexpected(std::move(status).error());
            if constexpr (kind == Link::unique) {
                if (entry.owner == Owner::unique && sourceField && entry.uniqueOwner == sourceField)
                    return id;
                entry.uniqueOwner = sourceField;
            }
            if (entry.owner != Owner::borrowed && !(owner == Owner::shared && entry.owner == owner))
                return fail("Conflicting owners in graph");
            entry.owner = owner;
        }
        if constexpr (kind == Link::weak) entry.weak = true;
        if (entry.weak && entry.owner == Owner::unique) return fail("Weak link to a unique object");
        if (fresh) {
            const auto parent = std::exchange(ownership.current, id);
            const auto enclosing = std::exchange(fields, FieldLookup::of(object));
            entry.constructing = constructed<T>;
            entry.source = object;
            entry.scan = [](const void* ptr, Path& path, const Subobjects::Sink& sink) {
                Subobjects::scan(*static_cast<const T*>(ptr), path, sink);
            };
            ++depth;
            auto payload = encode(*object);
            --depth;
            if (!payload) return std::unexpected(std::move(payload).error());
            nodes[id - 1].value = std::move(*payload);
            nodes[id - 1].constructing = false;
            fields = enclosing;
            ownership.current = parent;
        }
        return id;
    }

    template<class L, class Encode> Result<Id> edge(const L& pointer, Encode encode) {
        checkLink<L>();
        if (!excluded.empty() && std::find(excluded.begin(), excluded.end(), std::addressof(pointer)) != excluded.end())
            return Id{};
        if constexpr (link<L> == Link::raw && std::same_as<std::remove_const_t<Pointee<L>>, char>) {
            if (pointer) return fail("Use std::string for text or a vector for a character buffer");
        }
        if constexpr (link<L> == Link::weak || link<L> == Link::shared) {
            const auto& pin = [&]() -> decltype(auto) {
                if constexpr (link<L> == Link::weak) return pointer.lock();
                else return (pointer);
            }();
            if (bool(pin) != bool(pin.use_count())) return fail("Shared pointer has no object or owner");
            auto id = visit<link<L>>(pin.get(), encode);
            if (!id || !*id) return id;
            auto& node = nodes[*id - 1];
            if (node.control &&
                (node.control.owner_before(pin) || pin.owner_before(node.control)))
                return fail("Distinct shared owners for one address");
            if (!node.control) {
                node.control = pin;
                const auto [it, fresh] = controls.try_emplace(node.control, *id);
                if (!fresh && it->second != *id) hasSharedAliases = true;
            }
            return id;
        } else return visit<link<L>>(target(pointer), encode, std::addressof(pointer));
    }
};

template<class T> struct DeleteRoot {
    std::vector<std::shared_ptr<void>> pins;
    void operator()(T* root) noexcept {
        delete root;
        pins.clear();
    }
};

struct Slot {
    Owner owner;
    const std::type_info* type{};
    std::shared_ptr<void> storage;
    std::unique_ptr<void, void(*)(void*)> pending{nullptr, [](void*) {}};
    void* address{};
    bool claimed{};
    bool complete{};
    Path alias;
    const void* (*resolve)(void*, std::span<const Id>, const std::type_info&, bool){};
    void* (*member)(void*, Id, const std::type_info&){};

    explicit Slot(Owner kind) : owner(kind) {}
    template<class T, class... Args> T& create(Args&&... args) {
        if (owner == Owner::root) {
            storage = std::shared_ptr<T>(new T(std::forward<Args>(args)...), DeleteRoot<T>{});
            address = storage.get();
        } else if (owner == Owner::unique) {
            pending = {new T(std::forward<Args>(args)...), [](void* raw) { delete static_cast<T*>(raw); }};
            address = pending.get();
        } else {
            storage = std::make_shared<T>(std::forward<Args>(args)...);
            address = storage.get();
        }
        resolve = [](void* parent, std::span<const Id> path, const std::type_info& type, bool writable) {
            return Subobjects::find(*static_cast<T*>(parent), path, type, writable);
        };
        member = [](void* parent, Id requested, const std::type_info& expected) {
            void* result{};
            visitFields(*static_cast<T*>(parent), [&](Id id, const std::type_info& type, void* ptr) {
                if (requested == id && expected == type) result = ptr;
            });
            return result;
        };
        return *static_cast<T*>(address);
    }
};

struct Input {
    std::vector<Slot> nodes;
    Ownership ownership;
    std::size_t depth{};
    bool usesRoot{};
    bool stableField{};
    std::size_t routeSteps{};
    std::vector<std::function<Status()>> deferred;

    struct Scope {
        Input* input;
        bool wasStable;
        Scope(Input* state, bool stable) : input(state),
            wasStable(state && std::exchange(state->stableField, stable)) {}
        ~Scope() { if (input) input->stableField = wasStable; }
    };

    Status route(Path path) {
        if (path.size() < 2 || path.size() > maxDepth || !path.front() ||
            (routeSteps += path.size()) > maxNodes)
            return fail("Invalid graph route");
        nodes.back().alias = std::move(path);
        return {};
    }

    Status add(std::uint8_t mode) {
        if (mode > std::to_underlying(Owner::alias) || (mode == 0) != nodes.empty())
            return fail("Invalid graph ownership");
        nodes.emplace_back(static_cast<Owner>(mode));
        return {};
    }

    template<class T, class Decode> Status materialize(Id id, Decode& decode) {
        auto& slot = nodes[id - 1];
        if (slot.type) {
            if (*slot.type != typeid(T)) return fail("Incompatible object graph types");
            if (!slot.address) return fail("Cycle through a constructor. Provide a default constructor");
            return {};
        }
        if (depth >= maxDepth) return fail("Object graph too deep");
        const auto parent = std::exchange(ownership.current, id);
        slot.type = &typeid(T);
        ++depth;
        Scope scope(this, !constructed<T>);
        auto status = decode.template operator()<T>(id - 1, slot);
        slot.complete = status.has_value();
        --depth;
        ownership.current = parent;
        return status;
    }

    template<class L> Result<L> aliasValue(Id id) {
        using T = Pointee<L>;
        auto& node = nodes[id - 1];
        const auto& route = node.alias;
        auto& base = nodes[route.front() - 1];
        if (!base.resolve || !base.complete) return fail("Member link requires a fully restored owner");
        auto* object = base.resolve(base.address, std::span(route).subspan(1), typeid(T), !std::is_const_v<T>);
        if (!object) return fail("Invalid subobject type or path");
        auto* ptr = static_cast<T*>(const_cast<void*>(object));
        node.address = const_cast<void*>(object);
        if constexpr (link<L> == Link::raw) return ptr;
        else if constexpr (link<L> == Link::reference) return L(*ptr);
        else if constexpr (link<L> == Link::unique) return fail("A subobject cannot be unique");
        else return L(std::shared_ptr<T>(base.storage, ptr));
    }

    template<class L, class Decode> Status argument(Id id, Decode decode, std::optional<L>& target,
                                                    std::vector<std::function<Status()>>& after) {
        if (id && id <= nodes.size() && nodes[id - 1].owner == Owner::alias) {
            after.emplace_back([this, id, &target]() -> Status {
                auto result = edge<L>(id, []<class V>(std::size_t, Slot&) -> Status {
                    return fail("Unexpected node while resolving an alias");
                });
                if (!result) return std::unexpected(std::move(result).error());
                target.emplace(std::move(*result));
                return {};
            });
            return {};
        }
        auto item = edge<L>(id, decode);
        if (!item) return std::unexpected(std::move(item).error());
        target.emplace(std::move(*item));
        return {};
    }

    template<class L, class Decode> Result<L> edge(Id id, Decode decode, L* destination = nullptr) {
        checkLink<L>();
        constexpr auto kind = link<L>;
        using T = std::remove_const_t<Pointee<L>>;
        if (id == 0) {
            if constexpr (kind == Link::reference) return fail("Null reference");
            else return L{};
        }
        if constexpr (kind == Link::raw && std::same_as<T, char>)
            return fail("Use std::string for text or a vector for a character buffer");
        if constexpr (kind == Link::raw || kind == Link::reference) {
            if (id >= localField) {
                auto& parent = nodes[ownership.current - 1];
                if (!parent.member) return fail("Member link through a constructor");
                auto* ptr = static_cast<T*>(parent.member(parent.address, id, typeid(T)));
                if (!ptr) return fail("Invalid graph member");
                if (ownership.current == 1) usesRoot = true;
                if constexpr (kind == Link::raw) return ptr;
                else return L(*ptr);
            }
        }
        if (id > nodes.size()) return fail("Invalid graph reference");
        auto& slot = nodes[id - 1];
        if (slot.owner == Owner::alias) {
            if (slot.alias.empty() || slot.alias.front() > nodes.size()) return fail("Invalid alias owner");
            Id owner = slot.alias.front();
            auto& parent = nodes[owner - 1];
            if (parent.owner == Owner::alias || kind == Link::unique) return fail("Invalid alias chain");
            if constexpr (kind == Link::shared || kind == Link::weak) {
                if (parent.owner == Owner::unique) return fail("Alias has no shared control block");
                if constexpr (kind == Link::shared) {
                    if (parent.owner != Owner::shared) return fail("Invalid shared alias");
                    if (auto status = ownership.connect(owner); !status)
                        return std::unexpected(std::move(status).error());
                    parent.claimed = true;
                }
            }
            if (owner == 1) usesRoot = true;
            if constexpr (kind != Link::reference) {
                if (destination && stableField) {
                    if (deferred.size() >= maxNodes) return fail("Too many pending graph links");
                    deferred.emplace_back([this, id, destination]() -> Status {
                        auto result = aliasValue<L>(id);
                        if (!result) return std::unexpected(std::move(result).error());
                        *destination = std::move(*result);
                        return {};
                    });
                    return L{};
                }
            }
            return aliasValue<L>(id);
        }
        if constexpr (kind == Link::raw || kind == Link::weak) {
            if (slot.type && !slot.address && stableField && destination && *slot.type == typeid(T)) {
                if (kind == Link::weak && slot.owner == Owner::unique) return fail("Invalid weak link");
                if (id == 1) usesRoot = true;
                if (deferred.size() >= maxNodes) return fail("Too many pending graph links");
                deferred.emplace_back([this, id, destination]() -> Status {
                    auto& target = nodes[id - 1];
                    auto* value = static_cast<T*>(target.address);
                    if (!value) return fail("Missing target of deferred link");
                    if constexpr (kind == Link::raw) *destination = value;
                    else *destination = std::shared_ptr<T>(target.storage, value);
                    return {};
                });
                return L{};
            }
        }
        if constexpr (kind == Link::unique || kind == Link::shared) {
            constexpr auto owner = kind == Link::unique ? Owner::unique : Owner::shared;
            if (slot.owner != owner || (kind == Link::unique && slot.claimed))
                return fail("Invalid or cyclic graph ownership");
            if (auto status = ownership.connect(id); !status)
                return std::unexpected(std::move(status).error());
            slot.claimed = true;
        }
        if (kind == Link::weak && slot.owner == Owner::unique) return fail("Invalid weak link");
        if (id == 1) usesRoot = true;
        if (auto status = materialize<T>(id, decode); !status)
            return std::unexpected(std::move(status).error());
        auto* ptr = static_cast<T*>(slot.address);
        if constexpr (kind == Link::reference) return L(*ptr);
        else if constexpr (kind == Link::raw) return ptr;
        else if constexpr (kind == Link::unique) return L(static_cast<T*>(slot.pending.release()));
        else return L(std::shared_ptr<T>(slot.storage, ptr));
    }

    template<class T, class Decode> Result<std::shared_ptr<T>> root(bool stable, Decode decode) {
        if (nodes.empty()) return fail("Empty graph");
        if (auto status = materialize<T>(1, decode); !status)
            return std::unexpected(std::move(status).error());
        for (auto& resolve : deferred) if (auto status = resolve(); !status)
            return std::unexpected(std::move(status).error());
        auto& root = nodes.front();
        auto* lifetime = std::get_deleter<DeleteRoot<T>>(root.storage);
        if (!lifetime) return fail("Missing graph root");
        if (usesRoot && !stable) return fail("Self reference requires deserializeShared or loadShared");
        for (auto& node : nodes) {
            if (!node.address) return fail("Unreachable object in graph");
            if (node.owner == Owner::borrowed) {
                if (!stable) return fail("Borrowed object requires deserializeShared or loadShared");
                lifetime->pins.push_back(node.storage);
            } else if (node.owner != Owner::root && node.owner != Owner::alias && !node.claimed) return fail("Missing graph owner");
        }
        return std::shared_ptr<T>(root.storage, static_cast<T*>(root.address));
    }
};

}
