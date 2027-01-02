#pragma once

#if !ALPHA_PS1 && !ALPHA_MEGADRIVE
#include <Alpha/Engine/Animator.hpp>
#include <Alpha/Engine/SceneReplicas.hpp>
#include <memory>
#include <span>

namespace Alpha::Engine::Net {
namespace scene_fields {
struct Binding {
    unsigned networkId;
    ObjectId objectId;
    std::vector<Symbol> symbols{};
    unsigned capacity{}, payload{};
    std::vector<Clone> clones{};
    unsigned sourceId{}, parent{};

    // The function address is the grouping key. Specialize on T only so
    // every reflected path in one component shares the same ECS lookup.
    template<class T> static void* componentAddress(GameObject& object) {
        return object.getComponent<T>();
    }
    template<class T, auto... Path>
    void field(std::string_view component, std::string_view path) {
        using Value = std::remove_reference_t<decltype((std::declval<T&>() .* ... .* Path))>;
        symbols.push_back({std::string(component).append(".").append(path), &componentAddress<T>,
            {[](void* raw) -> void* { return &((*static_cast<T*>(raw)) .* ... .* Path); }, Scalar::of<Value>()}});
    }
    template<auto Vector> void vector(std::string_view path) {
        // Transform always selects all three axes. Resolve the member once.
        static_assert(std::is_trivially_copyable_v<Vec3> && sizeof(Vec3) == 12 && sizeof(float) == 4);
        symbols.push_back({std::string("Transform.").append(path), &componentAddress<Transform>,
            {[](void* raw) -> void* { return &(static_cast<Transform*>(raw)->*Vector); },
             {sizeof(Vec3), Scalar::Kind::Vector}}});
    }
    void transform(const NetworkTransform& mask) {
        if (mask.position) vector<&Transform::position>("position");
        if (mask.rotation) vector<&Transform::rotation>("rotation");
        if (mask.scale) vector<&Transform::scale>("scale");
    }
    void animator(const NetworkAnimator& mask) {
        if (mask.clip) field<Animator, &Animator::clip>("Animator", "clip");
        if (mask.playing) field<Animator, &Animator::playing>("Animator", "playing");
        if (mask.speed) field<Animator, &Animator::speed>("Animator", "speed");
        if (mask.tree) field<Animator, &Animator::tree>("Animator", "tree");
        if (mask.inputs) {
            field<Animator, &Animator::input0>("Animator", "input0");
            field<Animator, &Animator::input1>("Animator", "input1");
            field<Animator, &Animator::input2>("Animator", "input2");
            field<Animator, &Animator::input3>("Animator", "input3");
        }
    }
};

class Selection {
    GameObject& object_;
    Binding& binding_;
    std::string_view list_;
    unsigned matched_{};
public:
    Selection(GameObject& object, Binding& binding, std::string_view fields)
        : object_(object), binding_(binding), list_(fields) {}

    // Copy only local, registered component types. No type name, asset path
    // or constructor can be supplied by a peer.
    template<class T> void local() {
        if constexpr (!metadata<T>) {
            if ((binding_.capacity || binding_.parent) && object_.getComponent<T>() &&
                !std::ranges::contains(binding_.clones, &clone<T>))
                binding_.clones.push_back(&clone<T>);
        }
    }

    template<class T> void component(std::string_view name, auto enumerate) {
        static_assert(!metadata<T>);
        local<T>();
        if (!list_.contains(name) || !object_.getComponent<T>()) return;
        enumerate([&]<auto... Path>(std::string_view path) {
            for (auto rest = list_; !rest.empty();) {
                const auto item = rest.substr(0, rest.find(','));
                if (item.starts_with(name) && item.size() > name.size() && item[name.size()] == '.' &&
                    item.substr(name.size() + 1) == path) {
                    binding_.field<T, Path...>(name, path);
                    ++matched_;
                    return;
                }
                if (item.size() == rest.size()) break;
                rest.remove_prefix(item.size() + 1);
            }
        });
    }
    template<class T> void component(std::string_view name) {
        component<T>(name, [](auto visit) { visitNetworkFields<T>(visit); });
    }
    bool complete() const { return list_.empty() || matched_ == 1 + std::count(list_.begin(), list_.end(), ','); }
};

struct Schema {
    std::uint64_t value{14695981039346656037ull};
    void byte(unsigned char n) { value = (value ^ n) * 1099511628211ull; }
    void number(unsigned n) {
        for (unsigned shift = 0; shift < 32; shift += 8) byte(static_cast<unsigned char>(n >> shift));
    }
    void field(std::string_view name, Scalar scalar, std::string_view suffix = {}) {
        for (unsigned char c : name) byte(c);
        for (unsigned char c : suffix) byte(c);
        byte(0);
        byte(static_cast<unsigned char>(scalar.kind));
        byte(scalar.width);
    }
    void fields(const std::vector<Symbol>& symbols) {
        // Keep the same wire schema as three independently selected floats.
        unsigned count = unsigned(symbols.size());
        for (const auto& s : symbols)
            if (s.field.scalar.kind == Scalar::Kind::Vector) count += 2;
        number(count);
        for (const auto& s : symbols) {
            if (s.field.scalar.kind == Scalar::Kind::Vector) {
                for (auto axis : {".x", ".y", ".z"}) field(s.name, Scalar::of<float>(), axis);
            } else field(s.name, s.field.scalar);
        }
    }
};

}

// Build once per scene, resolve one runtime object and one component per group
// on each pass. No component address is trusted across ticks or ECS moves.
class SceneReplication {
    struct Object {
        scene_fields::ObjectId id;
        unsigned end;
    };
    struct Group {
        scene_fields::Component component;
        unsigned end;
    };
    std::vector<scene_fields::Binding> pending_;
    std::vector<Object> objects_;
    std::vector<Group> groups_;
    std::vector<scene_fields::Field> fields_;
    std::vector<void*> destinations_;
    std::unique_ptr<scene_fields::Replicas> replicas_;
    std::uint64_t schema_{};
    unsigned bytes_{};

    Result<bool> visit(auto& runtime, auto operation) const {
        unsigned group{}, field{};
        for (const auto& entry : objects_) {
            auto* object = runtime.findObject(entry.id);
            if (!object) return fail("Replicated object no longer exists");
            while (group < entry.end) {
                const auto& batch = groups_[group++];
                auto* component = batch.component(*object);
                if (!component) return fail("Replicated component no longer exists");
                while (field < batch.end) {
                    const auto& item = fields_[field];
                    if (!operation(field++, item.scalar, item.locate(component))) return false;
                }
            }
        }
        return true;
    }

    Result<bool> receiveFields(auto& runtime, const unsigned char* bytes) {
        auto* cursor = bytes;
        auto status = visit(runtime, [&](unsigned index, scene_fields::Scalar scalar, void* value) {
            destinations_[index] = value;
            const bool valid = scalar.valid(cursor);
            cursor += scalar.width;
            return valid;
        });
        if (!status || !*status) return status;
        // Commit only after the entire packet and all destination groups pass.
        cursor = bytes;
        for (unsigned i = 0; i < fields_.size(); ++i) {
            const auto scalar = fields_[i].scalar;
            scalar.copy(destinations_[i], cursor);
            cursor += scalar.width;
        }
        return true;
    }

public:
    // Pass the immediate parent template's network ID for every descendant.
    // Local-only children use their source ID and select no replicated fields.
    Status add(GameObject& object, unsigned sourceId, auto enumerate, unsigned parentTemplateId = 0) {
        if (schema_) return fail("Replication plan already finalized");
        const auto* identity = object.getComponent<NetworkIdentity>();
        const auto* transform = object.getComponent<NetworkTransform>();
        const auto* animator = object.getComponent<NetworkAnimator>();
        const auto* prefab = object.getComponent<NetworkPrefab>();
        const auto* prediction = object.getComponent<NetworkPrediction>();
        if (!identity) {
            if (transform || animator || prefab || prediction) return fail("Replicated components require NetworkIdentity");
            if (!parentTemplateId) return {};
        }
        if (object.getComponent<NetworkReplica>()) return fail("Use bindReplica for a saved instance");
        if (identity && !identity->valid()) return fail("Invalid or duplicate NetworkIdentity field path");
        const unsigned id = identity && identity->networkId ? identity->networkId : sourceId;
        if (!id || !object.id()) return fail("NetworkIdentity requires a stable nonzero ID");
        scene_fields::Binding binding{id, object.id()};
        binding.sourceId = sourceId;
        binding.parent = parentTemplateId;
        if (prefab && parentTemplateId) return fail("Only the root of a replica tree may declare NetworkPrefab");
        if (prefab) {
            if (!prefab->valid()) return fail("Invalid network prefab capacity");
            binding.capacity = prefab->capacity;
        }
        const bool dynamic = prefab || parentTemplateId;
        if (dynamic && object.getComponent<NetworkSession>()) return fail("NetworkSession cannot be replicated");
        if (prediction && (!prediction->valid() || !transform || !transform->position))
            return fail("NetworkPrediction requires a valid player, speed and NetworkTransform.position");
        if (dynamic && prediction) binding.clones.push_back(&scene_fields::clone<NetworkPrediction>);
        if (transform) binding.transform(*transform);
        if (animator) {
            if (!object.getComponent<Animator>()) return fail("NetworkAnimator requires Animator");
            binding.animator(*animator);
        }
        const std::string_view fields = identity ? std::string_view(identity->fields) : std::string_view{};
        if (!fields.empty() || dynamic) {
            scene_fields::Selection selection(object, binding, fields);
            if (dynamic) selection.local<Animator>();
            enumerate(selection);
            if (!selection.complete()) return fail("Unresolved replicated fields: " + std::string(fields));
        }
        if (dynamic) object.setActive(false);
        pending_.push_back(std::move(binding));
        return {};
    }
    Status add(GameObject& object, unsigned sourceId) {
        return add(object, sourceId, [](auto&) {});
    }

    Status finalize() {
        if (schema_) return fail("Replication plan already finalized");
        std::ranges::sort(pending_, {}, &scene_fields::Binding::networkId);
        for (unsigned i = 1; i < pending_.size(); ++i)
            if (pending_[i].networkId == pending_[i - 1].networkId) return fail("Duplicate NetworkIdentity ID");
        scene_fields::ReplicaLayout layout;
        if (auto s = layout.build(pending_); !s) return s;
        unsigned size{}, count{};
        for (auto& entry : pending_) {
            entry.payload = 0;
            std::ranges::sort(entry.symbols, {}, &scene_fields::Symbol::name);
            std::string_view last;
            for (const auto& symbol : entry.symbols) {
                if (symbol.name == last) return fail("Duplicate replication path: " + symbol.name);
                last = symbol.name;
                if (entry.payload > NetworkSession::maxBytes - symbol.field.scalar.width)
                    return fail("Replicated scene exceeds 32 KiB");
                entry.payload += symbol.field.scalar.width;
            }
            unsigned required = entry.payload;
            if (entry.capacity) {
                if (entry.capacity > (NetworkSession::maxBytes - size) / (entry.payload + 4))
                    return fail("Replicated scene exceeds 32 KiB");
                required = (entry.payload + 4) * entry.capacity;
            } else {
                count += unsigned(entry.symbols.size());
            }
            if (required > NetworkSession::maxBytes - size) return fail("Replicated scene exceeds 32 KiB");
            size += required;
        }
        fields_.reserve(count);
        destinations_.resize(count);
        scene_fields::Schema hash;
        for (const auto& entry : pending_) {
            hash.number(entry.networkId);
            if (entry.capacity) {
                hash.number(entry.parent ? ~1u : ~0u);
                if (entry.parent) hash.number(entry.parent);
                hash.number(entry.capacity);
            }
            hash.fields(entry.symbols);
            if (entry.capacity || entry.symbols.empty()) continue;
            scene_fields::Component last{};
            for (const auto& symbol : entry.symbols) {
                if (symbol.component != last) {
                    last = symbol.component;
                    groups_.push_back({last, unsigned(fields_.size())});
                }
                fields_.push_back(symbol.field);
                ++groups_.back().end;
            }
            objects_.push_back({entry.objectId, unsigned(groups_.size())});
        }
        if (!layout.order.empty()) replicas_ = std::make_unique<scene_fields::Replicas>(pending_, layout);
        std::vector<scene_fields::Binding>().swap(pending_);
        bytes_ = size;
        schema_ = hash.value ? hash.value : 1;
        return {};
    }
    std::uint64_t schema() const { return schema_; }
    unsigned bytes() const { return bytes_; }
    // Hooks are borrowed only for this operation. Implement created(object,
    // parent), restored(object, parent) -> Status and/or removing(object).
    template<class Hooks = scene_fields::NoReplicaHooks>
    [[nodiscard]] Result<GameObject*> spawn(scene_fields::ReplicaRuntime auto& runtime, unsigned prefabId,
                                            Hooks&& hooks = {}) {
        if (!replicas_) return fail("No network prefabs registered");
        return replicas_->spawn(runtime, prefabId, hooks);
    }
    [[nodiscard]] Status bindReplica(GameObject& actor) {
        if (!replicas_) return fail("No network prefabs registered");
        return replicas_->bind(actor);
    }
    template<class Hooks = scene_fields::NoReplicaHooks>
    [[nodiscard]] Status finishRestore(scene_fields::ReplicaRuntime auto& runtime, Hooks&& hooks = {}) {
        return replicas_ ? replicas_->finishRestore(runtime, hooks) : Status{};
    }
    std::uint64_t replicaVersion() const { return replicas_ ? replicas_->version() : 0; }
    void eachReplica(auto&& visit) const {
        if (replicas_) replicas_->each(visit);
    }
    GameObject* find(auto& runtime, unsigned id) const {
        return replicas_ ? replicas_->find(runtime, id) : nullptr;
    }
    // Resolve another node of the same live generation, e.g. the muzzle
    // of a specific vehicle, without searching other instances.
    GameObject* find(auto& runtime, unsigned id, unsigned templateId) const {
        return replicas_ ? replicas_->find(runtime, id, templateId) : nullptr;
    }
    template<class Hooks = scene_fields::NoReplicaHooks>
    [[nodiscard]] Status despawn(scene_fields::ReplicaRuntime auto& runtime, unsigned id, Hooks&& hooks = {}) {
        if (!replicas_) return fail("No network prefabs registered");
        return replicas_->despawn(runtime, id, hooks);
    }
    template<class Hooks = scene_fields::NoReplicaHooks>
    [[nodiscard]] Status clearReplicas(scene_fields::ReplicaRuntime auto& runtime, Hooks&& hooks = {}) {
        return replicas_ ? replicas_->clear(runtime, hooks) : Status{};
    }

    Status capture(auto& runtime, std::span<unsigned char> out) const {
        if (!schema_ || out.size() != bytes_) return fail("Unexpected replication buffer size");
        auto* cursor = out.data();
        auto status = visit(runtime, [&](unsigned, scene_fields::Scalar scalar, void* value) {
            scalar.copy(cursor, value);
            const bool valid = scalar.valid(cursor);
            cursor += scalar.width;
            return valid;
        });
        if (!status) return fail(std::move(status).error());
        if (!*status) return fail("Invalid replicated number or boolean");
        if (replicas_) return replicas_->capture(runtime, cursor);
        return {};
    }

    // An invalid packet is recoverable. A missing local binding needs the
    // caller to repair or rebuild the scene.
    template<class Hooks = scene_fields::NoReplicaHooks>
    Result<bool> receive(auto& runtime, std::span<const unsigned char> in, Hooks&& hooks = {}) {
        if (!schema_) return fail("Replication plan has not been finalized");
        if (in.size() != bytes_) return false;
        if (!replicas_) return receiveFields(runtime, in.data());
        if constexpr (!scene_fields::ReplicaRuntime<decltype(runtime)>) {
            return fail("Network prefabs require object creation and destruction");
        } else {
            auto* cursor = in.data();
            for (const auto& field : fields_) {
                if (!field.scalar.valid(cursor)) return false;
                cursor += field.scalar.width;
            }
            if (!replicas_->validate(cursor)) return false;
            if (auto status = replicas_->stage(runtime, hooks); !status) {
                if (auto cleanup = replicas_->discard(runtime, hooks); !cleanup) return fail(std::move(cleanup).error());
                return fail(std::move(status).error());
            }
            auto status = receiveFields(runtime, in.data());
            if (!status || !*status) {
                if (auto cleanup = replicas_->discard(runtime, hooks); !cleanup) return fail(std::move(cleanup).error());
                return status;
            }
            if (auto s = replicas_->commit(runtime, cursor, hooks); !s) return fail(std::move(s).error());
            return true;
        }
    }

    template<class Hooks = scene_fields::NoReplicaHooks>
    Status apply(auto& runtime, std::span<const unsigned char> in, Hooks&& hooks = {}) {
        auto result = receive(runtime, in, hooks);
        if (!result) return fail(std::move(result).error());
        if (!*result) return fail("Invalid replication packet");
        return {};
    }
};
}
#endif
