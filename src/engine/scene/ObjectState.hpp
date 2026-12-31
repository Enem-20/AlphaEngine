#pragma once

#include <Alpha/Engine/GameObject.hpp>
#include <map>
#include <memory>
#include <span>
#include <vector>

namespace Alpha::Engine::detail {

struct Instance {
    const Behaviour* api;
    void* state;
    bool awake{}, active{}, started{};
    bool hasStorage{};
    union {
        const NativeScript* script{};
        NativeScriptStorage* storage;
    };
    const NativeScript* binding() const noexcept { return hasStorage ? storage->binding : script; }

    static Result<std::unique_ptr<Instance>> make(const Behaviour&, const Host&, const std::string&);
    ~Instance() {
        if (hasStorage) storage->binding->release(storage);
        api->destroy(state);
    }
    void tick(Object& object, bool enabled, float dt);
    void shutdown(Object& object);
    Result<std::string> snapshot(bool document = false) const;
    Status restore(Object& object, std::string_view bytes, bool document = false);
};

struct Attachment {
    GameObject::Handle handle;
    std::string type, argument;
    bool enabled = true;
    bool restoringState{};
    std::unique_ptr<Instance> instance;

    void detach(ObjectState& object);
};

using Codecs = std::map<std::string, ComponentCodec, std::less<>>;

struct Data {
    using Storage = std::unique_ptr<void, void(*)(void*) noexcept>;
    const Codecs::value_type* descriptor;
    Storage value;
    bool awake{}, active{}, started{}, added{}, removing{}, retired{};
#if ALPHA_DOCUMENT_FORMATS
    struct Extensions {
        Json::Object fields;
        Json::Object changes;
    };
    std::unique_ptr<Extensions> extensions{};
#endif
    const ComponentScript* script() const {
        auto* native = descriptor->second.native;
        return native ? native->script : nullptr;
    }
};

struct ComponentEdit {
    void* data{};
    const ComponentCodec* codec{};
    union {
        std::byte bytes[64];
        Instance* script;
    };
    Data::Storage backup{nullptr, nullptr};
    bool capture(Data& component);
    void restore() noexcept;
};

struct ObjectState {
    World& world;
    std::uint64_t id;
    const std::size_t groupIndex;
    std::string name;
    Transform transform;
    std::uint32_t componentMask{};
    std::vector<Data> components;
    std::uint64_t compositionRevision{};
    std::vector<ComponentEdit> edits;
    bool active = true;
    bool simulating{}, changing{}, retiring{}, patching{}, staging{};
    unsigned scripted{};
    void finishChanges(bool commit);
    void componentEvents(float dt, GameInput input);
    void shutdownComponent(Data&);
    std::vector<std::unique_ptr<Attachment>> behaviours;
    std::span<Instance* const> stagedPeers;

    ObjectState(World& world, std::uint64_t id, std::string name, std::size_t group)
        : world(world), id(id), groupIndex(group), name(std::move(name)) {}
    Object view() noexcept;
    ComponentReader reader() const noexcept;
    NativeView bindings() noexcept;
    std::uint64_t componentRevision() const noexcept;
    std::vector<Data>::iterator lowerBound(std::string_view type) noexcept;
    Data& insertAt(std::vector<Data>::iterator, const Codecs::value_type&, Data::Storage);
    Result<void*> insertData(const Codecs::value_type& descriptor, Data::Storage value);
    void* getData(const char*, std::size_t, std::size_t) noexcept;
};

}
