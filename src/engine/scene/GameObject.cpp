#include "core/World.hpp"
#include "ScriptReload.hpp"
#include <Alpha/Engine/detail/DesktopScene.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace Alpha::Engine {
namespace detail {
namespace {

auto componentLowerBound(auto& components, std::string_view type) noexcept {
    return std::lower_bound(components.begin(), components.end(), type,
        [](const Data& data, std::string_view name) { return data.descriptor->first < name; });
}

// A set bit is only a hint. Collisions and bits left behind on removal
// always fall back to the full name check, including across module boundaries.
std::uint32_t componentBit(std::string_view name) noexcept {
    // Component names often share a namespace. Sample their suffix in constant time.
    const auto length = name.size();
    if (!length) return 0;
    const auto suffix = name[length >= 4 ? length - 4 : 0];
    return 1u << ((length + 7u * suffix + name.back()) & 31u);
}

ComponentView readComponent(const void* context, const char* name) noexcept {
    if (!name) return {};
    const auto& components = static_cast<const ObjectState*>(context)->components;
    const std::string_view key(name);
    const auto exact = componentLowerBound(components, key);
    const Data* match = nullptr;
    if (exact != components.end() && exact->descriptor->first == key) match = &*exact;
    else {
        for (const auto& data : components) {
            const auto* native = data.descriptor->second.native;
            if (!native || native->name != key) continue;
            if (match) return {};
            match = &data;
        }
    }
    if (!match) return {};
    const auto& codec = match->descriptor->second;
    return {match->value.get(), codec.fields, codec.fieldCount, &codec};
}

void* findBehaviour(void* context, const Behaviour* api, const char* argument) noexcept {
    if (!api || !argument || !*argument) return nullptr;
    const std::string_view key(argument);
    void* exact{};
    void* alias{};
    bool ambiguous = false;
    const auto& object = *static_cast<ObjectState*>(context);
    for (std::size_t i = 0; i < object.behaviours.size(); ++i) {
        const auto& b = object.behaviours[i];
        if (!b->enabled && !b->restoringState && (!b->instance || !b->instance->awake)) continue;
        const auto* instance = object.stagedPeers.empty() ? b->instance.get() : object.stagedPeers[i];
        if (!instance || instance->api != api) continue;
        const std::string_view path(b->argument);
        if (path == key) {
            if (exact) return nullptr;
            exact = instance->state;
        } else if (!exact && !ambiguous) {
            const auto filename = path.substr(path.find_last_of("/\\") + 1);
            if (filename.substr(0, filename.rfind('.')) == key) {
                ambiguous = alias != nullptr;
                alias = instance->state;
            }
        }
    }
    if (exact) return exact;
    return ambiguous ? nullptr : alias;
}

}

Result<std::unique_ptr<Instance>> Instance::make(const Behaviour& behaviour, const Host& host,
                                                  const std::string& argument) {
    auto* state = behaviour.create(&host, argument.c_str());
    if (!state) return fail(std::string("Cannot instantiate ") + behaviour.type);
    return std::unique_ptr<Instance>(new Instance{&behaviour, state});
}

void Instance::tick(Object& object, bool enabled, float dt) {
    if (!awake && enabled) {
        api->onEvent(state, &object, Event::Awake, 0);
        awake = true;
    }
    if (active != enabled) {
        api->onEvent(state, &object, enabled ? Event::OnEnable : Event::OnDisable, 0);
        active = enabled;
    }
    if (!active) return;
    if (!started) {
        api->onEvent(state, &object, Event::Start, 0);
        started = true;
    }
    api->onEvent(state, &object, Event::Update, dt);
}

void Instance::shutdown(Object& object) {
    if (active) api->onEvent(state, &object, Event::OnDisable, 0);
    if (awake) api->onEvent(state, &object, Event::OnDestroy, 0);
}

void Attachment::detach(ObjectState& object) {
    if (!instance) return;
    auto retiring = std::move(instance);
    ++object.compositionRevision;
    auto view = object.view();
    retiring->shutdown(view);
}

Object ObjectState::view() noexcept {
    return {id, name.c_str(), &transform, this,
            [](void* context, const char* type, std::size_t size, std::size_t alignment) noexcept {
                return static_cast<ObjectState*>(context)->getData(type, size, alignment);
            }, bindings(), groupIndex, findBehaviour, reader(), active};
}

ComponentReader ObjectState::reader() const noexcept {
    return {this, readComponent, components.size(),
        [](const void* context, std::size_t i, const char** alias) noexcept -> const char* {
            const auto& entries = static_cast<const ObjectState*>(context)->components;
            if (i >= entries.size()) return nullptr;
            const auto& codec = entries[i].descriptor->second;
            if (alias) *alias = codec.native ? codec.native->name : nullptr;
            return codec.type;
        }};
}

std::vector<Data>::iterator ObjectState::lowerBound(std::string_view type) noexcept {
    return componentLowerBound(components, type);
}

Data& ObjectState::insertAt(std::vector<Data>::iterator it, const Codecs::value_type& descriptor, Data::Storage value) {
    auto& entry = *components.insert(it, Data{&descriptor, std::move(value)});
    componentMask |= componentBit(descriptor.first);
    world.scene.noteComponent(componentHintKey(descriptor.first));
    if (entry.script()) ++scripted;
    return entry;
}

Result<void*> ObjectState::insertData(const Codecs::value_type& descriptor, Data::Storage value) {
    const auto it = !components.empty() && components.back().descriptor->first < descriptor.first
        ? components.end() : lowerBound(descriptor.first);
    if (it != components.end() && it->descriptor == &descriptor)
        return fail("Duplicate component: " + descriptor.first);
    auto* result = insertAt(it, descriptor, std::move(value)).value.get();
    ++compositionRevision;
    world.scene.invalidateMembership();
    world.scene.invalidateSchedule();
    return result;
}

void* ObjectState::getData(const char* type, std::size_t size, std::size_t alignment) noexcept {
    if (!type || components.empty()) return nullptr;
    // A typed query often originates in the same module as registration.
    // For short lists a bounded pointer scan avoids strlen and lexical comparisons.
    // Identical names in different shared libraries can have distinct addresses.
    auto checked = [&](const Data& item) -> void* {
        const auto& codec = item.descriptor->second;
        if (item.retired || item.removing || codec.size != size || codec.alignment != alignment)
            return nullptr;
        return item.value.get();
    };
    if (components.size() == 1) {
        const auto& item = components.front();
        auto* value = checked(item);
        if (!value || item.descriptor->second.type == type) return value;
        return item.descriptor->first == std::string_view(type) ? value : nullptr;
    }
    if (components.size() <= 4)
        for (const auto& item : components)
            if (item.descriptor->second.type == type) return checked(item);
    const std::string_view name(type);
    if (!(componentMask & componentBit(name))) return nullptr;
    if (components.size() <= 4) {
        for (const auto& item : components)
            if (item.descriptor->first == name) return checked(item);
        return nullptr;
    }
    auto it = lowerBound(name);
    if (it == components.end() || it->descriptor->first != name) return nullptr;
    return checked(*it);
}

void SceneStore::detach(const Plugin& plugin) {
    for (auto& object : objects)
        for (auto& b : object->state_->behaviours)
            if (plugin.find(b->type)) b->detach(*object->state_);
    invalidateSchedule();
}

bool ComponentEdit::capture(Data& component) {
    data = component.value.get();
    codec = &component.descriptor->second;
    if (codec->trivial && codec->size <= sizeof(bytes)) {
        std::memcpy(bytes, data, codec->size);
        return true;
    }
    if (!codec->copy || (!codec->trivial && !codec->swap)) return false;
    backup = Data::Storage(codec->copy(data), codec->destroy);
    return bool(backup);
}

void ComponentEdit::restore() noexcept {
    if (codec->trivial) std::memcpy(data, backup ? backup.get() : bytes, codec->size);
    else codec->swap(data, backup.get());
}

Status SceneStore::Checkpoint::capture() {
    values.reserve(object.components.size());
    for (auto& data : object.components) {
        ComponentEdit edit{};
        if (!edit.capture(data))
            return fail(std::string("Cannot safely roll back component ") + data.descriptor->second.type);
        values.push_back(std::move(edit));
    }
    return {};
}

SceneStore::Checkpoint::~Checkpoint() {
    if (committed) return;
    object.transform = transform;
    for (auto& edit : values) edit.restore();
}

Result<SceneStore::Replacements> SceneStore::stage(const Host& host, const Plugin* current,
                                                  const Plugin& candidate) {
    Replacements transaction;
    auto& staged = transaction.scripts;
    std::vector<Instance*> peers;
    for (auto& object : objects) {
        auto& state = *object->state_;
        const auto first = staged.size();
        peers.clear();
        for (auto& b : state.behaviours) {
            auto* peer = b->instance.get();
            if (const auto* descriptor = candidate.find(b->type)) {
                auto instance = Instance::make(*descriptor, host, b->argument);
                if (!instance) return std::unexpected(std::move(instance).error());
                peer = instance->get();
                staged.push_back({state, *b, std::move(*instance)});
            } else if (current && current->find(b->type)) {
                return fail("Replacement omits attached behaviour: " + b->type);
            }
            peers.push_back(peer);
        }
        if (first == staged.size()) continue;

        bool captured = false;
        for (auto& replacement : std::span(staged).subspan(first)) {
            auto* previous = replacement.attachment.instance.get();
            if (!previous || !previous->awake || !previous->api->save) continue;
            if (!captured) {
                auto checkpoint = std::unique_ptr<Checkpoint>(new (std::nothrow) Checkpoint(state));
                if (!checkpoint) return fail("Cannot allocate component checkpoint");
                if (auto result = checkpoint->capture(); !result) return std::unexpected(std::move(result).error());
                transaction.checkpoints.push_back(std::move(checkpoint));
                captured = true;
            }
            auto snapshot = previous->snapshot();
            if (!snapshot) return std::unexpected(std::move(snapshot).error());
            auto view = state.view();
            auto& next = *replacement.instance;
            state.stagedPeers = peers;
            auto status = next.restore(view, *snapshot);
            state.stagedPeers = {};
            if (!status) return std::unexpected(std::move(status).error());
            next.awake = next.started = true;
            next.active = previous->active;
        }
    }
    return transaction;
}

void SceneStore::attach(Replacements staged) {
    for (auto& checkpoint : staged.checkpoints) checkpoint->committed = true;
    for (auto& [object, attachment, instance] : staged.scripts) {
        attachment.instance = std::move(instance);
        ++object.compositionRevision;
    }
    invalidateSchedule();
}

Result<GameObject*> SceneStore::create(World& world, std::string name) {
    auto object = std::unique_ptr<GameObject>(new (std::nothrow) GameObject(world, nextId, std::move(name), nextGroup));
    if (!object) return fail("Cannot allocate game object");
    ++nextId;
    nextGroup = (nextGroup + 1) % groupCount_;
    objects.push_back(std::move(object));
    invalidateMembership();
    invalidateSchedule();
    return objects.back().get();
}

GameObject* SceneStore::find(std::uint64_t id) const noexcept {
    const auto distance = nextId - id;
    if (distance && distance <= objects.size()) {
        auto* object = objects[objects.size() - distance].get();
        if (object->state_->id == id) return object;
    }
    auto it = orderedObjectIds ? std::ranges::lower_bound(objects, id, {}, &GameObject::id)
                               : std::ranges::find(objects, id, &GameObject::id);
    return it != objects.end() && (*it)->id() == id ? it->get() : nullptr;
}

Status SceneStore::destroy(std::uint64_t id) {
    if (!std::erase_if(objects, [id](auto& o) { return o->id() == id; })) return fail("Unknown object ID");
    invalidateMembership();
    invalidateSchedule();
    return {};
}

void SceneStore::restore(Objects& pending, std::uint64_t next) {
    objects.swap(pending);
    orderedObjectIds = std::ranges::is_sorted(objects, {}, &GameObject::id);
    nextGroup = objects.size() % groupCount_;
    nextId = next;
    invalidateMembership();
    invalidateSchedule();
}

bool DesktopScene::containsHints(std::uint32_t key) const noexcept {
    return world_->scene.containsHints(key);
}

Result<std::uint64_t> DesktopScene::membershipRevision() const {
    if (auto status = world_->requireOwner(); !status) return fail(status.error());
    return world_->scene.membershipRevision();
}

Result<unsigned> DesktopScene::reloadBehaviour(std::string_view language, std::string_view path,
                                               std::string_view source, float dt) {
    if (auto status = world_->access.requireIdle(); !status) return fail(status.error());
    if (!std::isfinite(dt) || dt < 0) return fail("Invalid script delta time");
    for (auto rest = path;;) {
        auto slash = rest.find('/');
        auto part = rest.substr(0, slash);
        if (part.empty() || part == ".." || part == "." || part.contains('\0') || part.find_first_of("\\:") != part.npos)
            return fail("Invalid script path");
        if (slash == rest.npos) break;
        rest.remove_prefix(slash + 1);
    }
    for (const auto& [_, plugin] : world_->modules.entries()) {
        const auto* type = plugin->find(language);
        if (!type) continue;
        const auto* provider = plugin->api->service<ScriptReloadProvider>();
        if (!provider) return fail("Script reload is not supported by this module");
        ScriptReloadBatch batch;
        for (auto& object : world_->scene.objects) batch.collect(*object->state_, *type, path);
        return batch.apply(*world_, *plugin, *provider, std::string(path), source, dt);
    }
    return 0u;
}

Status DesktopScene::clearBehaviourSources(std::string_view language, bool pin) {
    if (auto status = world_->access.requireIdle(); !status) return status;
    for (const auto& [_, plugin] : world_->modules.entries())
        if (plugin->find(language))
            if (const auto* provider = plugin->api->service<ScriptReloadProvider>()) provider->clear(plugin->state, pin);
    return {};
}

void DesktopScene::eachObject(void* context, void (*visit)(void*, GameObject&)) {
    if (!world_->requireOwner()) return;
    const auto& objects = world_->scene.objects;
    const auto& revision = world_->host.sceneRevision;
    const auto scene = revision;
    if (!world_->scene.orderedObjectIds) {
        std::vector<std::uint64_t> ids;
        ids.reserve(objects.size());
        for (const auto& object : objects) ids.push_back(object->id());
        for (std::size_t i = 0; i < ids.size(); ++i) {
            auto* object = i < objects.size() && objects[i]->id() == ids[i]
                ? objects[i].get() : findObject(ids[i]);
            if (object && !world_->creations.hidden(ids[i])) visit(context, *object);
            if (revision != scene) return;
        }
        return;
    }

    const auto end = world_->scene.nextId;
    for (std::size_t i = 0; i < objects.size();) {
        auto& object = *objects[i];
        const auto id = object.state_->id;
        if (id >= end) break;
        if (!world_->creations.hidden(id)) visit(context, object);
        if (revision != scene) return;
        if (i < objects.size() && objects[i]->state_->id == id) ++i;
        else i = std::ranges::upper_bound(objects, id, {}, &GameObject::id) - objects.begin();
    }
}

}

GameObject::GameObject(detail::World& world, std::uint64_t id, std::string name, std::size_t group)
    : state_(std::make_unique<detail::ObjectState>(world, id, std::move(name), group)) {}

GameObject::~GameObject() {
    if (state_->scripted && !state_->staging)
        for (auto& data : state_->components) state_->shutdownComponent(data);
    for (auto& b : state_->behaviours) b->detach(*state_);
}

std::uint64_t GameObject::id() const noexcept { return state_->id; }
const std::string& GameObject::name() const noexcept { return state_->name; }
Transform& GameObject::transform() noexcept { return state_->transform; }
const Transform& GameObject::transform() const noexcept { return state_->transform; }
ComponentReader GameObject::components() const noexcept { return state_->reader(); }
bool GameObject::active() const noexcept { return state_->active; }
void GameObject::setActive(bool active) noexcept {
    if (state_->world.requireOwner()) state_->active = active;
}

Result<void*> GameObject::addData(detail::ComponentCodec codec, const void* initial) {
    auto descriptor = state_->world.registerCodec(codec);
    if (!descriptor) return std::unexpected(std::move(descriptor).error());
    detail::Data::Storage data(codec.copy(initial), codec.destroy);
    if (!data) return fail(std::string("Cannot copy component: ") + codec.type);
    return state_->insertData(**descriptor, std::move(data));
}

void* GameObject::getData(const char* type, std::size_t size, std::size_t alignment) noexcept {
    return state_->getData(type, size, alignment);
}

Status GameObject::removeData(const char* type) {
    if (auto status = state_->world.requireOwner(); !status) return status;
    if (!type || !*type) return fail("Empty component type");
    const auto it = state_->lowerBound(type);
    if (it == state_->components.end() || it->descriptor->first != type)
        return fail(std::string("Missing component: ") + type);
    state_->shutdownComponent(*it);
    if (it->script()) --state_->scripted;
    state_->components.erase(it);
    state_->world.scene.invalidateMembership();
    state_->world.scene.invalidateSchedule();
    ++state_->compositionRevision;
    return {};
}

Result<GameObject::Handle> GameObject::addBehaviour(std::string type, std::string argument) {
    auto& world = state_->world;
    if (auto status = world.requireOwner(); !status)
        return std::unexpected(std::move(status).error());
    if (argument.find('\0') != argument.npos) return fail("Invalid behaviour argument");
    const auto* api = world.modules.findBehaviour(type);
    if (!api) return fail("Unknown behaviour: " + type);
    auto attachment = std::make_unique<detail::Attachment>();
    auto handle = attachment->handle = world.scene.nextId;
    attachment->type = std::move(type);
    attachment->argument = std::move(argument);
    auto instance = detail::Instance::make(*api, world.host, attachment->argument);
    if (!instance) return std::unexpected(std::move(instance).error());
    attachment->instance = std::move(*instance);
    ++world.scene.nextId;
    state_->behaviours.push_back(std::move(attachment));
    ++state_->compositionRevision;
    world.scene.invalidateSchedule();
    return handle;
}

Status GameObject::setEnabled(Handle handle, bool enabled) {
    if (auto status = state_->world.requireOwner(); !status) return status;
    for (auto& b : state_->behaviours) {
        if (b->handle != handle) continue;
        if (b->enabled != enabled) {
            b->enabled = enabled;
            ++state_->compositionRevision;
        }
        return {};
    }
    return fail("Unknown behaviour handle");
}

Status GameObject::removeBehaviour(Handle handle) {
    if (auto status = state_->world.requireOwner(); !status) return status;
    auto& list = state_->behaviours;
    auto it = std::find_if(list.begin(), list.end(), [handle](auto& b) { return b->handle == handle; });
    if (it == list.end()) return fail("Unknown behaviour handle");
    (*it)->detach(*state_);
    list.erase(it);
    ++state_->compositionRevision;
    state_->world.scene.invalidateSchedule();
    return {};
}

}
