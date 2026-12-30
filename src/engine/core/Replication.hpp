#pragma once
#include <Alpha/Engine/FixedArchive.hpp>
#include <array>
#include <span>
#include <type_traits>

namespace Alpha::Engine::Net {

// Whole value component. A single declaration in the snapshot opts in to
// replicating its stored fields. Use a partial group for private game state.
template<class T> struct Replicate {
    static_assert(std::is_trivially_copyable_v<T>);
    using Component = T;
    T value{};
};

// The packet defines the allow-list. Each nested record names its source
// component and contains just the public value fields to be replicated.
// No lookup table, offsets or type erasure survive compilation.
template<class State>
struct Projection {
private:
#if ALPHA_HAS_STATIC_REFLECTION
    template<class Component> static consteval auto source(std::meta::info wire) {
        using namespace std::meta;
        for (auto field : binary::storedMembers<Component>())
            if (is_public(field) && !is_bit_field(field) && has_identifier(field) &&
                identifier_of(field) == identifier_of(wire) && is_same_type(type_of(field), type_of(wire)))
                return field;
        return info{};
    }
#endif
    static bool visit(auto& state, auto operation) {
        using Group = std::remove_cvref_t<decltype(state)>;
        if constexpr (requires { typename Group::Component; }) return operation(state);
        else return fixed_detail::fields(state, [&](auto&... group) { return (visit(group, operation) && ...); });
    }
    static auto* component(auto& object, const auto& group) {
        return object.template getComponent<typename std::remove_cvref_t<decltype(group)>::Component>();
    }
    template<class T>
    static void copy(T& dst, const T& src) {
        if constexpr (std::is_bounded_array_v<T>) {
            for (unsigned i = 0; i < std::extent_v<T>; ++i) copy(dst[i], src[i]);
        } else if constexpr (fixed_detail::arrayExtent<T> != ~std::size_t{}) {
            for (unsigned i = 0; i < dst.size(); ++i) copy(dst[i], src[i]);
#if ALPHA_HAS_STATIC_REFLECTION
        } else if constexpr (binary::userRecord<T>()) {
            // A nested record may also carry local caches and injected
            // dependencies. Only project the fields present on the wire.
            static constexpr auto fields = binary::storedMembers<T>();
            template for (constexpr auto field : fields) {
                static_assert(std::meta::is_public(field), "Network component fields must be public");
                copy(dst.[:field:], src.[:field:]);
            }
#endif
        } else dst = src;
    }

public:
    template<bool Write, class Group, class Component>
    static void transfer(Group& group, Component& component) {
        using Wire = std::remove_cv_t<Group>;
        using Source = typename Wire::Component;
        static_assert(std::is_same_v<std::remove_cv_t<Component>, Source>);
        constexpr bool whole = std::is_same_v<Wire, Replicate<Source>>;
        auto& data = [&]() -> auto& {
            if constexpr (whole) return group.value;
            else return group;
        }();
#if ALPHA_HAS_STATIC_REFLECTION
        static constexpr auto fields = binary::storedMembers<std::remove_cvref_t<decltype(data)>>();
        template for (constexpr auto field : fields) {
            constexpr auto member = source<Source>(field);
            static_assert(member != std::meta::info{}, "Missing or incompatible network component field");
            if constexpr (Write) copy(component.[:member:], data.[:field:]);
            else copy(data.[:field:], component.[:member:]);
        }
#else
        // The C++23 compatibility build needs an explicit member list.
        if constexpr (whole) {
            if constexpr (Write) component = data;
            else data = component;
        } else fixed_detail::fields(group, [&](auto&... values) {
            Wire::members(component, [&](auto&... members) {
                if constexpr (Write) ((members = values), ...);
                else ((values = members), ...);
            });
        });
#endif
    }

    static bool ready(auto& object, const State& state) {
        return visit(state, [&](const auto& group) { return component(object, group) != nullptr; });
    }
    [[nodiscard]] static Result<State> capture(const auto& object) {
        State state{};
        if (!visit(state, [&](auto& group) {
            auto* src = component(object, group);
            if (!src) return false;
            transfer<false>(group, *src);
            return true;
        })) return fail("Missing network component");
        return state;
    }
    [[nodiscard]] static Status apply(auto& object, const State& state) {
        if (!ready(object, state)) return fail("Missing network component");
        visit(state, [&](const auto& group) {
            transfer<true>(group, *component(object, group));
            return true;
        });
        return {};
    }
};

// Each message has its own schema. No pointers, host handles or dynamic
// containers on the wire. Version the payload when its semantics change.
template<class Message>
struct Packet {
    static_assert(std::is_trivially_copyable_v<Message> && fixedSchema<Message>() != 0);
    static Result<unsigned> encode(const Message& message, std::span<unsigned char> bytes) {
        if (bytes.size() > ~0u) return fail("Network packet too large");
        return saveFixed(bytes.data(), unsigned(bytes.size()), message);
    }
    static Result<Message> decode(std::span<const unsigned char> bytes) {
        if (bytes.size() > ~0u) return fail("Network packet too large");
        FixedReader in(bytes.data(), bytes.size(), fixedSchema<Message>(), 0);
        Message message{};
        if (!in.read(message) || !in.finish()) return fail("Invalid network packet");
        return message;
    }
};

// Sequence arithmetic uses a window shorter than half the counter range.
constexpr bool newer(unsigned a, unsigned b) { return a != b && a - b < 0x80000000u; }

template<class Input, unsigned Bundle = 4>
struct Commands {
    static_assert(Bundle > 0);
    unsigned session{}, first{}, count{};
    std::array<Input, Bundle> inputs{};
    unsigned stamp{}, previousSession{};
    std::uint64_t ticket{};
};

// Every packet carries the oldest unacknowledged commands. A lost packet
// delays simulation on the authority, but cannot duplicate a player action.
template<class State, class Input, unsigned Capacity = 64>
class Prediction {
    static_assert(Capacity && (Capacity & (Capacity - 1)) == 0 && Capacity < 0x80000000u);
    std::array<Input, Capacity> queue_{};
    unsigned ack_{}, next_{};
    State local_{};
    auto& at(unsigned cursor) const { return queue_[cursor % Capacity]; }
public:
    explicit Prediction(State initial = {}, unsigned acknowledged = 0)
        : ack_(acknowledged), next_(acknowledged), local_(initial) {}
    const State& value() const { return local_; }
    unsigned pending() const { return next_ - ack_; }
    unsigned acknowledged() const { return ack_; }
    [[nodiscard]] bool push(const Input& input, auto step) {
        if (pending() == Capacity) return false;
        if constexpr (std::is_void_v<decltype(step(local_, input))>) step(local_, input);
        else {
            auto value = local_;
            if (!step(value, input)) return false;
            local_ = value;
        }
        queue_[next_++ % Capacity] = input;
        return true;
    }
    template<unsigned Bundle = 4> Commands<Input, Bundle> commands(unsigned session) const {
        Commands<Input, Bundle> result{session, ack_ + 1};
        while (result.count < Bundle && result.count < pending()) {
            result.inputs[result.count] = at(ack_ + result.count);
            ++result.count;
        }
        return result;
    }
    bool accepts(unsigned ack) const { return ack - ack_ <= pending(); }
    [[nodiscard]] bool reconcile(const State& authoritative, unsigned ack, auto step) {
        if (!accepts(ack)) return false;
        State value = authoritative;
        for (unsigned i = 0; i < next_ - ack; ++i) {
            const auto& input = at(ack + i);
            if constexpr (std::is_void_v<decltype(step(value, input))>) step(value, input);
            else if (!step(value, input)) return false;
        }
        ack_ = ack;
        local_ = value;
        return true;
    }
};

template<class State, unsigned Max>
struct Snapshot {
    struct Entity { unsigned id{}; State state{}; };
    unsigned session{}, tick{}, ack{}, owner{}, count{};
    std::array<Entity, Max> entities{};
    unsigned echo{};
    std::uint64_t ticket{};
    const State* find(unsigned id) const {
        if (count > Max) return nullptr;
        for (unsigned i = 0; i < count; ++i)
            if (entities[i].id == id) return &entities[i].state;
        return nullptr;
    }
    [[nodiscard]] bool add(unsigned id, const State& state) {
        if (!id || count >= Max || find(id)) return false;
        entities[count++] = {id, state};
        return true;
    }
    // Keep the highest-priority entries in descending order. Equal priorities
    // retain source order. A valid entity below the cut is simply not visible.
    [[nodiscard]] bool select(unsigned id, const State& state, auto rank, unsigned reserved = 0) {
        if (!id || reserved > count || count > Max || find(id)) return false;
        Entity entry{id, state};
        const auto score = rank(entry);
        unsigned i = count;
        while (i > reserved && rank(entities[i - 1]) < score) {
            if (i < Max) entities[i] = entities[i - 1];
            --i;
        }
        if (i < Max) entities[i] = entry;
        if (count < Max) ++count;
        return true;
    }
    bool valid(auto validate) const {
        if (!session || count > Max || (owner && !find(owner))) return false;
        for (unsigned i = 0; i < count; ++i) {
            const auto& e = entities[i];
            if (!e.id || find(e.id) != &e.state || !validate(e.state)) return false;
        }
        return true;
    }
};

// Own only replicas, never objects the client already had. The projection
// defines the replicated component subset. Validate all states and stage
// all spawns before projecting the first one into an existing entity.
template<class State, unsigned Max>
class Replicas {
    struct Entry { unsigned id{}; std::uint64_t handle{}; };
    std::array<Entry, Max> entries_{};
    unsigned session_, tick_{};
    bool received_{};
public:
    explicit Replicas(unsigned session) : session_(session) {}
    Replicas(const Replicas&) = delete;
    Replicas& operator=(const Replicas&) = delete;

    [[nodiscard]] Status reset(auto& runtime, unsigned session) {
        for (auto& entry : entries_) {
            if (entry.id && runtime.findObject(entry.handle))
                if (auto s = runtime.destroyObject(entry.handle); !s) return s;
            entry = {};
        }
        session_ = session;
        received_ = false;
        return {};
    }

    auto* find(auto& runtime, unsigned id) const {
        for (auto e : entries_)
            if (id && e.id == id) return runtime.findObject(e.handle);
        return decltype(runtime.findObject(0)){};
    }
    // Prepare multiple replica sets in one Runtime transaction. Validation
    // and all fallible spawns finish before removing or writing old objects.
    struct Plan { std::array<Entry, Max> entries{}; };

    [[nodiscard]] Status prepare(auto& runtime, const Snapshot<State, Max>& snapshot, Plan& plan,
                                 auto validate, auto spawn, auto ready) const {
        if (snapshot.session != session_ || (received_ && !newer(snapshot.tick, tick_)) ||
            !snapshot.valid(validate)) return fail("Invalid or stale snapshot");
        plan = {};
        for (unsigned i = 0; i < snapshot.count; ++i) {
            const auto& entity = snapshot.entities[i];
            auto* object = find(runtime, entity.id);
            if (!object) {
                auto result = spawn(runtime, entity.id);
                if (!result) return fail(result.error());
                object = *result;
                if (!object) return fail("Missing network replica");
            }
            if (!ready(*object, entity.state)) return fail("Incomplete network replica");
            plan.entries[i] = {entity.id, object->id()};
        }
        return {};
    }

    [[nodiscard]] Status commit(auto& runtime, const Snapshot<State, Max>& snapshot, const Plan& plan) {
        for (auto e : entries_)
            if (e.id && !snapshot.find(e.id) && runtime.findObject(e.handle))
                if (auto s = runtime.destroyObject(e.handle); !s) return s;
        entries_ = plan.entries;
        tick_ = snapshot.tick;
        received_ = true;
        return {};
    }

    template<class Ready = decltype([](auto&, const State&) { return true; })>
    [[nodiscard]] Status apply(auto& runtime, const Snapshot<State, Max>& snapshot,
                               auto validate, auto spawn, auto project, Ready ready = {}) {
        Plan plan{};
        auto stage = [&]() -> Status {
            if (auto s = prepare(runtime, snapshot, plan, validate, spawn, ready); !s) return s;
            return commit(runtime, snapshot, plan);
        };
        if (auto s = runtime.withObjectRollback(stage); !s) return s;
        for (unsigned i = 0; i < snapshot.count; ++i)
            project(*runtime.findObject(entries_[i].handle), snapshot.entities[i].state);
        return {};
    }
};
}
