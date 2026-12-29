#pragma once
#include <Alpha/Engine/FixedArchive.hpp>
#include <array>
#include <span>
#include <type_traits>

namespace Alpha::Engine::Net {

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
    [[nodiscard]] bool push(const Input& input, auto step) {
        if (pending() == Capacity) return false;
        queue_[next_++ % Capacity] = input;
        step(local_, input);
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
        ack_ = ack;
        local_ = authoritative;
        for (unsigned i = 0; i < pending(); ++i) step(local_, at(ack + i));
        return true;
    }
};

template<class State, unsigned Max>
struct Snapshot {
    struct Entity { unsigned id{}; State state{}; };
    unsigned session{}, tick{}, ack{}, owner{}, count{};
    std::array<Entity, Max> entities{};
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

    auto* find(auto& runtime, unsigned id) const {
        for (auto e : entries_)
            if (id && e.id == id) return runtime.findObject(e.handle);
        return decltype(runtime.findObject(0)){};
    }
    [[nodiscard]] Status apply(auto& runtime, const Snapshot<State, Max>& snapshot,
                               auto validate, auto spawn, auto project) {
        if (snapshot.session != session_ || (received_ && !newer(snapshot.tick, tick_)) ||
            !snapshot.valid(validate)) return fail("Invalid or stale snapshot");
        std::array<Entry, Max> next{};
        // The spawn callback may only create and initialise new replicas.
        auto stage = [&]() -> Status {
            for (unsigned i = 0; i < snapshot.count; ++i) {
                const auto& entity = snapshot.entities[i];
                auto* object = find(runtime, entity.id);
                if (!object) {
                    auto result = spawn(runtime, entity.id);
                    if (!result) return fail(result.error());
                    object = *result;
                    if (!object) return fail("Missing network replica");
                }
                next[i] = {entity.id, object->id()};
            }
            return {};
        };
        if (auto s = runtime.withObjectRollback(stage); !s) return s;
        for (auto e : entries_)
            if (e.id && !snapshot.find(e.id) && runtime.findObject(e.handle))
                if (auto s = runtime.destroyObject(e.handle); !s) return s;
        entries_ = next;
        for (unsigned i = 0; i < snapshot.count; ++i)
            project(*runtime.findObject(entries_[i].handle), snapshot.entities[i].state);
        tick_ = snapshot.tick;
        received_ = true;
        return {};
    }
};
}
