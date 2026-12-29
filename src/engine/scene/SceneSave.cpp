#include "core/World.hpp"
#include <Alpha/Engine/detail/SceneArchive.hpp>
#include <Alpha/Engine/FixedArchive.hpp>

#include <algorithm>
#include <functional>
#include <limits>
#include <unordered_set>

namespace Alpha::Engine {
namespace {

template<class Payload> struct ComponentRecord {
    std::string kind;
    Payload data;
};

template<class Payload> struct ScriptState {
    bool active;
    Payload data;
};

template<class Payload> struct ScriptRecord {
    std::uint64_t handle;
    std::string kind, argument;
    bool enabled;
    std::optional<ScriptState<Payload>> state;
};

template<class Payload> struct ObjectRecord {
    std::uint64_t id;
    std::string name;
    Transform transform;
    bool active;
    std::vector<ComponentRecord<Payload>> components;
    std::vector<ScriptRecord<Payload>> behaviours;
};

template<class Payload> struct Scene {
    static constexpr auto type = "Alpha.Scene.v1";
    std::uint64_t nextId;
    Payload progress;
    std::vector<ObjectRecord<Payload>> objects;
};

struct ExtendedScene {
    static constexpr auto type = "Alpha.Scene.Extension.v1";
    Scene<std::string> scene;
    std::string extension;
};

Result<std::string> saveExtensionData(detail::World& world) {
    detail::RuntimeAccess::Activation guard(world.access);
    auto measure = FixedWriter::measure(detail::SaveConnection::schema);
    if (auto status = world.saveExtension.write(measure); !status) return fail(status.error());
    auto size = measure.finish();
    if (!size || *size > binary::maxBytes) return fail("Invalid save extension size");
    std::string bytes(*size, '\0');
    FixedWriter out(bytes.data(), *size, detail::SaveConnection::schema);
    if (auto status = world.saveExtension.write(out); !status) return fail(status.error());
    auto written = out.finish();
    if (!written || *written != *size) return fail("Save extension changed while writing");
    return bytes;
}

bool append(void* context, const char* data, std::size_t length) noexcept {
    auto& out = *static_cast<std::string*>(context);
    if ((!data && length) || length > binary::maxBytes - out.size()) return false;
    if (length) out.append(data, length);
    return true;
}

#if ALPHA_DOCUMENT_FORMATS
struct ScriptedFields {
    bool awake{}, active{}, started{};
    Json::Object fields;
};

template<class Payload> Status captureFields(const detail::Data& data, Payload& out) {
    const auto& codec = data.descriptor->second;
    if (!codec.toDocument) return fail("Missing script component codec");
    Value value;
    if (auto status = codec.toDocument(data.value.get(), value); !status) return status;
    auto* fields = value.getIf<Json::Object>();
    if (!fields) return fail("Expected component fields");
    if (data.extensions) fields->insert(data.extensions->fields.begin(), data.extensions->fields.end());
    auto document = toValue(ScriptedFields{data.awake, data.active, data.started, std::move(*fields)});
    if (!document) return std::unexpected(std::move(document).error());
    if constexpr (std::same_as<Payload, Value>) out = std::move(*document);
    else {
        auto bytes = encodeDocument(*document, "cbor");
        if (!bytes) return std::unexpected(std::move(bytes).error());
        out = std::move(*bytes);
    }
    return {};
}

template<class Payload>
Status restoreFields(detail::ObjectState& object, const detail::Codecs::value_type& descriptor, const Payload& bytes) {
    const auto& codec = descriptor.second;
    if (!codec.fromDocument || !codec.toDocument || !codec.create) return fail("Missing script component codec");
    auto saved = [&]() -> Result<ScriptedFields> {
        if constexpr (std::same_as<Payload, Value>) return fromValue<ScriptedFields>(bytes);
        else {
            auto document = decodeDocument(bytes, "cbor");
            if (!document) return std::unexpected(std::move(document).error());
            return fromValue<ScriptedFields>(*document);
        }
    }();
    if (!saved) return std::unexpected(std::move(saved).error());
    detail::Data::Storage initial(codec.create(), codec.destroy);
    if (!initial) return fail("Cannot allocate component defaults");
    Value defaults;
    if (auto status = codec.toDocument(initial.get(), defaults); !status) return status;
    auto* fields = defaults.getIf<Json::Object>();
    if (!fields) return fail("Expected component fields");
    for (auto& [key, value] : *fields)
        if (auto node = saved->fields.extract(key)) value = std::move(node.mapped());
    auto decoded = codec.fromDocument(defaults);
    if (!decoded || !*decoded) return fail("Invalid fields for " + descriptor.first);
    auto inserted = object.insertData(descriptor, detail::Data::Storage(*decoded, codec.destroy));
    if (!inserted) return std::unexpected(std::move(inserted).error());
    auto& data = *object.lowerBound(descriptor.first);
    data.awake = saved->awake;
    data.active = saved->active;
    data.started = saved->started;
    if (!saved->fields.empty()) {
        data.extensions = std::make_unique<detail::Data::Extensions>();
        data.extensions->fields = std::move(saved->fields);
    }
    return {};
}
#endif

template<class Payload> Status capture(const detail::ObjectState& object, ObjectRecord<Payload>& record) {
    record.id = object.id;
    record.name = object.name;
    record.transform = object.transform;
    record.active = object.active;
    record.components.reserve(object.components.size());
    for (const auto& data : object.components) {
        const auto& [kind, codec] = *data.descriptor;
        auto& component = record.components.emplace_back(kind, Payload{});
#if ALPHA_DOCUMENT_FORMATS
        if (data.script()) {
            if (auto status = captureFields(data, component.data); !status)
                return std::unexpected(std::move(status).error());
            continue;
        }
        if constexpr (std::same_as<Payload, Value>) {
            if (!codec.toDocument) return fail("Missing document codec for " + kind);
            auto status = codec.toDocument(data.value.get(), component.data);
            if (!status) return std::unexpected(std::move(status).error());
        } else
#endif
        {
            auto bytes = codec.encode(data.value.get());
            if (!bytes) return std::unexpected(std::move(bytes).error());
            component.data = std::move(*bytes);
        }
    }

    record.behaviours.reserve(object.behaviours.size());
    for (const auto& b : object.behaviours) {
        auto& script = record.behaviours.emplace_back(b->handle, b->type, b->argument, b->enabled, std::nullopt);
        const auto* instance = b->instance.get();
        if (!instance) return fail("Cannot save unloaded behaviour " + b->type);
        if (instance->awake && instance->api->save) {
            auto& state = script.state.emplace();
            state.active = instance->active;
#if ALPHA_DOCUMENT_FORMATS
            if constexpr (std::same_as<Payload, Value>) {
                auto bytes = instance->snapshot(true);
                if (!bytes) return std::unexpected(std::move(bytes).error());
                auto document = decodeDocument(*bytes, "json");
                if (!document) return std::unexpected(std::move(document).error());
                state.data = std::move(*document);
            } else
#endif
            {
                auto bytes = instance->snapshot();
                if (!bytes) return std::unexpected(std::move(bytes).error());
                state.data = std::move(*bytes);
            }
        }
    }
    return {};
}

template<class Payload> Status validate(detail::World& world, Scene<Payload>& scene) {
    if (!scene.nextId || scene.nextId == std::numeric_limits<std::uint64_t>::max())
        return fail("Invalid next object ID");
    const bool ordered = std::ranges::none_of(scene.objects, [](const auto& o) { return !o.behaviours.empty(); }) &&
        std::ranges::adjacent_find(scene.objects, std::greater_equal{}, &ObjectRecord<Payload>::id) == scene.objects.end();
    std::unordered_set<std::uint64_t> ids;
    if (!ordered) ids.reserve(scene.objects.size());
    auto checkId = [&](std::uint64_t id) -> Status {
        if (!id || id >= scene.nextId || (!ordered && !ids.insert(id).second))
            return fail("Invalid or duplicate object ID or behaviour handle");
        return {};
    };
    for (auto& object : scene.objects) {
        if (auto status = checkId(object.id); !status) return status;
        for (auto& component : object.components) {
            if (auto status = world.resolveComponent(component.kind); !status) return status;
        }
        for (const auto& script : object.behaviours) {
            if (auto status = checkId(script.handle); !status) return status;
            const auto* api = world.modules.findBehaviour(script.kind);
            if (!api) return fail("Missing behaviour " + script.kind);
            if (script.state && !api->load)
                return fail("Behaviour no longer supports saved state: " + script.kind);
            if (script.argument.find('\0') != std::string::npos)
                return fail("Invalid behaviour argument");
        }
    }
    return {};
}

template<class Payload> Status restoreData(const detail::World& world, detail::ObjectState& object, const ObjectRecord<Payload>& record) {
    object.active = record.active;
    object.transform = record.transform;
    object.components.reserve(record.components.size());
    for (const auto& [kind, bytes] : record.components) {
        auto found = world.codecs.find(kind);
        if (found == world.codecs.end()) return fail("Unknown component " + kind);
        const auto& codec = found->second;
        detail::Data::Storage data(nullptr, codec.destroy);
#if ALPHA_DOCUMENT_FORMATS
        if (codec.native && codec.native->script) {
            if (auto status = restoreFields(object, *found, bytes); !status) return status;
            continue;
        }
        if constexpr (std::same_as<Payload, Value>) {
            if (!codec.fromDocument) return fail("Missing document codec for " + kind);
            auto decoded = codec.fromDocument(bytes);
            if (!decoded) return std::unexpected(std::move(decoded).error());
            data.reset(*decoded);
        } else
#endif
        {
            auto decoded = codec.decode(bytes);
            if (!decoded) return std::unexpected(std::move(decoded).error());
            data.reset(*decoded);
        }
        if (!data)
            return fail("Invalid component data for " + kind + " on " + object.name);
        auto inserted = object.insertData(*found, std::move(data));
        if (!inserted) return std::unexpected(std::move(inserted).error());
    }
    return {};
}

template<class Payload> Status restoreScripts(detail::ObjectState& object, const ObjectRecord<Payload>& record) {
    auto& world = object.world;
    object.behaviours.reserve(record.behaviours.size());
    for (const auto& script : record.behaviours) {
        auto b = std::make_unique<detail::Attachment>();
        b->handle = script.handle;
        b->type = script.kind;
        b->argument = script.argument;
        b->enabled = script.enabled;
        b->restoringState = script.state.has_value();
        const auto& api = *world.modules.findBehaviour(script.kind);
        auto instance = detail::Instance::make(api, world.host, b->argument);
        if (!instance) return std::unexpected(std::move(instance).error());
        b->instance = std::move(*instance);
        object.behaviours.push_back(std::move(b));
        ++object.compositionRevision;
    }
    auto view = object.view();
    for (std::size_t i = 0; i < record.behaviours.size(); ++i) {
        const auto& script = record.behaviours[i];
        const auto& b = object.behaviours[i];
        if (script.state) {
#if ALPHA_DOCUMENT_FORMATS
            if constexpr (std::same_as<Payload, Value>) {
                auto bytes = encodeDocument(script.state->data, "json");
                if (!bytes) return std::unexpected(std::move(bytes).error());
                if (auto status = b->instance->restore(view, *bytes, true); !status) return status;
            } else
#endif
            {
                if (auto status = b->instance->restore(view, script.state->data); !status) return status;
            }
        }
    }
    return {};
}

#if ALPHA_DOCUMENT_FORMATS
struct SceneDocument {
    std::string schema;
    bool hasProgress;
    Scene<Value> scene;
};

struct ExtendedSceneDocument {
    std::string schema;
    bool hasProgress;
    Scene<Value> scene;
    std::string extension;
};

Result<std::string> extensionText(detail::World& world) {
    auto bytes = saveExtensionData(world);
    if (!bytes) return bytes;
    if (bytes->size() > binary::maxBytes / 2) return fail("Save extension exceeds document limit");
    constexpr char digits[] = "0123456789abcdef";
    std::string text;
    text.reserve(bytes->size() * 2);
    for (unsigned char value : *bytes) {
        text.push_back(digits[value >> 4]);
        text.push_back(digits[value & 15]);
    }
    return text;
}

Status decodeExtension(std::string& text) {
    if (text.size() % 2) return fail("Invalid save extension length");
    auto digit = [](char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    for (std::size_t i = 0; i < text.size(); i += 2) {
        const int high = digit(text[i]), low = digit(text[i + 1]);
        if (high < 0 || low < 0) return fail("Invalid save extension encoding");
        text[i / 2] = char(high * 16 + low);
    }
    text.resize(text.size() / 2);
    return {};
}
#endif

}

Status GameObject::captureRegion(FixedArchive<false>& out) const {
    if (auto s = state_->world.requireOwner(); !s) return s;
#if !ALPHA_DOCUMENT_FORMATS
    if (state_->scripted) return fail("Script component state unavailable. Mark this object Always");
#endif
    for (const auto& b : state_->behaviours) {
        if (!b->instance || !b->instance->api->save || !b->instance->api->load)
            return fail("Behaviour needs save and load for streaming: " + b->type);
    }
    ObjectRecord<std::string> record{};
    if (auto s = capture(*state_, record); !s) return s;
    record.id = 0; // The stable key is the scene ID, not this incarnation's runtime handle.
    for (auto& script : record.behaviours) script.handle = 0;
    auto data = serialize(record);
    if (!data) return fail(data.error());
    if (data->size() > ~0u || !out.write(unsigned(data->size()))) return fail("World object too large");
    return out.writeBytes(data->data(), unsigned(data->size()));
}

// These defaults have never ticked. Release their storage without running events.
void GameObject::discardRegionDefaults() {
    if (state_->components.empty() && state_->behaviours.empty()) return;
    state_->behaviours.clear();
    state_->components.clear();
    state_->scripted = 0;
    ++state_->compositionRevision;
    state_->world.scene.invalidateMembership();
    state_->world.scene.invalidateSchedule();
}

Status GameObject::restoreRegion(FixedArchive<true>& in) {
    if (auto s = state_->world.requireOwner(); !s) return s;
    unsigned size{};
    if (!state_->components.empty() || !state_->behaviours.empty() || !in.read(size))
        return fail("World restore needs a new object");
    auto data = in.readBytes(size);
    if (!data) return fail(data.error());
    auto record = deserialize<ObjectRecord<std::string>>(
        std::string_view(reinterpret_cast<const char*>(*data), size));
    if (!record || record->id || record->name != state_->name)
        return fail("Invalid world object record");
    auto& world = state_->world;
    for (auto& component : record->components)
        if (auto status = world.resolveComponent(component.kind); !status) return status;
    auto next = world.scene.nextId;
    for (auto& script : record->behaviours) {
        const auto* api = world.modules.findBehaviour(script.kind);
        if (script.handle || !api || !api->save || !api->load || script.argument.find('\0') != std::string::npos ||
            next == std::numeric_limits<Handle>::max())
            return fail("Invalid or unavailable world behaviour");
        script.handle = next++;
    }
    if (auto s = restoreData(world, *state_, *record); !s) return s;
    for (auto& data : state_->components)
        if (data.script()) data.active = false;
    if (record->behaviours.empty()) return {};
    if (auto s = restoreScripts(*state_, *record); !s) return s;
    // Eviction sent OnDisable. Let the first enabled tick send OnEnable,
    // while preserving Awake and Start for scripts that already ran.
    for (auto& b : state_->behaviours) {
        if (!b->restoringState) continue;
        b->restoringState = false;
        b->instance->awake = b->instance->started = true;
    }
    world.scene.nextId = next;
    world.scene.invalidateSchedule();
    return {};
}

Result<std::string> detail::Instance::snapshot(bool document) const {
    std::string bytes;
    const auto save = document ? api->saveDocument : api->save;
    if (!save || !save(state, append, &bytes))
        return fail(std::string("Cannot save behaviour ") + api->type);
    return bytes;
}

Status detail::Instance::restore(Object& object, std::string_view bytes, bool document) {
    const auto load = document ? api->loadDocument : api->load;
    if (!load || !load(state, &object, bytes.data(), bytes.size()))
        return fail(std::string("Cannot restore behaviour ") + api->type + " on " + object.name);
    return {};
}

Status detail::SceneArchive::attachSaveExtension(SaveExtension& extension) {
    if (auto status = world_->access.requireOwner(); !status) return status;
    return world_->saveExtension.attach(extension);
}

Result<std::string> detail::SceneArchive::snapshot(std::string_view format, std::string progress,
                                                   const Json::Value* document) const {
    if (auto status = world_->access.requireIdle(); !status)
        return std::unexpected(std::move(status).error());
    auto collect = [&]<class Payload>(Payload extra) -> Result<Scene<Payload>> {
        Scene<Payload> scene{world_->scene.nextId, std::move(extra), {}};
        scene.objects.resize(world_->scene.objects.size());
        auto status = world_->scene.parallelObjects(world_->jobs, world_->modules, [&](std::size_t i) -> Status {
            return capture(*world_->scene.objects[i]->state_, scene.objects[i]);
        }, 16);
        if (!status) return std::unexpected(std::move(status).error());
        return scene;
    };
    if (format.empty() || format == "asav") {
        auto scene = collect(std::move(progress));
        if (!scene) return std::unexpected(std::move(scene).error());
        if (world_->saveExtension) {
            auto extension = saveExtensionData(*world_);
            if (!extension) return extension;
            return serialize(ExtendedScene{std::move(*scene), std::move(*extension)});
        }
        return serialize(*scene);
    }
#if ALPHA_DOCUMENT_FORMATS
    auto scene = collect(document ? *document : Value{});
    if (!scene) return std::unexpected(std::move(scene).error());
    if (world_->saveExtension) {
        auto extension = extensionText(*world_);
        if (!extension) return extension;
        return serialize(ExtendedSceneDocument{ExtendedScene::type, document != nullptr, std::move(*scene),
                                               std::move(*extension)}, format);
    }
    SceneDocument file{Scene<Value>::type, document != nullptr, std::move(*scene)};
    return serialize(file, format);
#else
    (void)document;
    return fail("Document formats unavailable in this build");
#endif
}

Status detail::SceneArchive::restore(std::string_view bytes, std::string_view format, const ProgressReader& progress) {
    if (auto status = world_->access.requireIdle(); !status) return status;
    return applySnapshot(bytes, format, progress);
}

Status detail::SceneArchive::applySnapshot(std::string_view bytes, std::string_view format, const ProgressReader& progress) {
    if (auto status = world_->requireOwner(); !status) return status;
    auto apply = [&]<class Payload>(Scene<Payload>& scene, bool hasProgress, std::string_view extension = {}) -> Status {
        if (auto status = validate(*world_, scene); !status) return status;
        if (bool(progress) != hasProgress)
            return fail("Use the same game-wide progress type when saving and loading");
        SaveConnection::Restore transaction(world_->saveExtension);
        if (world_->saveExtension) {
            RuntimeAccess::Activation guard(world_->access);
            FixedReader in(extension.data(), unsigned(extension.size()), SaveConnection::schema, binary::maxBytes);
            const auto key = &ObjectRecord<Payload>::id;
            std::unordered_set<std::uint64_t> unordered;
            if (!std::ranges::is_sorted(scene.objects, {}, key)) {
                unordered.reserve(scene.objects.size());
                for (const auto& object : scene.objects) unordered.insert(object.id);
            }
            auto contains = [&](unsigned long long id) {
                return unordered.empty() ? std::ranges::binary_search(scene.objects, id, {}, key)
                                         : unordered.contains(id);
            };
            if (auto status = transaction.stage(in, contains); !status) return status;
        }
        if (progress) {
            Status status;
            if constexpr (std::is_same_v<Payload, std::string>) status = progress(scene.progress, nullptr);
            else status = progress({}, &scene.progress);
            if (!status) return status;
        }

        std::vector<std::unique_ptr<GameObject>> pending(scene.objects.size());
        auto restored = world_->jobs.parallelFor(pending.size(), [&](std::size_t i) {
            auto& record = scene.objects[i];
            pending[i].reset(new GameObject(*world_, record.id, std::move(record.name),
                                            i % world_->host.objectGroupCount));
            pending[i]->state_->staging = true;
            return restoreData(*world_, *pending[i]->state_, record);
        }, 16);
        if (!restored) return restored;
        for (std::size_t i = 0; i < pending.size(); ++i) {
            if (auto status = restoreScripts(*pending[i]->state_, scene.objects[i]); !status) return status;
        }

        for (std::size_t i = 0; i < pending.size(); ++i) {
            pending[i]->state_->staging = false;
            const auto& attached = pending[i]->state_->behaviours;
            for (std::size_t j = 0; j < attached.size(); ++j) {
                if (const auto& state = scene.objects[i].behaviours[j].state) {
                    attached[j]->restoringState = false;
                    auto& instance = *attached[j]->instance;
                    instance.awake = instance.started = true;
                    instance.active = state->active;
                }
            }
        }
        world_->scene.restore(pending, scene.nextId);
        ++world_->host.sceneRevision;
        transaction.commit();
        return {};
    };
    if (format.empty() || format == "asav") {
        if (world_->saveExtension) {
            auto file = deserialize<ExtendedScene>(bytes);
            if (!file) return fail(file.error());
            return apply(file->scene, !file->scene.progress.empty(), file->extension);
        }
        auto scene = deserialize<Scene<std::string>>(bytes);
        if (!scene) return std::unexpected(std::move(scene).error());
        return apply(*scene, !scene->progress.empty());
    }
#if ALPHA_DOCUMENT_FORMATS
    if (world_->saveExtension) {
        auto file = deserialize<ExtendedSceneDocument>(bytes, format);
        if (!file) return fail(file.error());
        if (file->schema != ExtendedScene::type) return fail("Unsupported extended scene schema");
        if (auto status = decodeExtension(file->extension); !status) return status;
        return apply(file->scene, file->hasProgress, file->extension);
    }
    auto file = deserialize<SceneDocument>(bytes, format);
    if (!file) return std::unexpected(std::move(file).error());
    if (file->schema != Scene<Value>::type) return fail("Unsupported scene schema");
    return apply(file->scene, file->hasProgress);
#else
    return fail("Document formats unavailable in this build");
#endif
}

Result<std::string> detail::SceneArchive::serializeGame(std::string_view format) const {
    return snapshot(format, {}, nullptr);
}

Status detail::SceneArchive::deserializeGame(std::string_view bytes, std::string_view format) {
    return restore(bytes, format, {});
}

Status detail::SceneArchive::writeSlot(const std::filesystem::path& path, std::string_view bytes, bool document) {
    return document ? writeDocumentFile(path, bytes) : writeSaveFile(path, bytes);
}

Status detail::SceneArchive::saveGame(const std::filesystem::path& path) const {
    auto format = detail::slotFormat(path);
    if (!format) return std::unexpected(std::move(format).error());
    auto bytes = serializeGame(*format);
    if (!bytes) return std::unexpected(std::move(bytes).error());
    return writeSlot(path, *bytes, !format->empty());
}

std::future<Status> detail::SceneArchive::saveGameAsync(std::filesystem::path path) {
    auto format = detail::slotFormat(path);
    if (!format) return failedSave(std::move(format).error());
    return queueSave(std::move(path), serializeGame(*format), !format->empty());
}

std::future<Status> detail::SceneArchive::failedSave(std::string message) {
    std::promise<Status> result;
    result.set_value(fail(std::move(message)));
    return result.get_future();
}

std::future<Status> detail::SceneArchive::queueSave(std::filesystem::path path, Result<std::string> bytes, bool document) {
    if (!bytes) return failedSave(std::move(bytes).error());
    return world_->jobs.submit([path = std::move(path), bytes = std::move(*bytes), document] {
        return writeSlot(path, bytes, document);
    });
}

Status detail::SceneArchive::loadSlot(const std::filesystem::path& path, const ProgressReader& progress) {
    if (auto status = world_->access.requireIdle(); !status) return status;
    auto format = detail::slotFormat(path);
    if (!format) return std::unexpected(std::move(format).error());
    auto bytes = format->empty() ? readSaveFile(path) : readDocumentFile(path);
    if (!bytes) return std::unexpected(std::move(bytes).error());
    return restore(*bytes, *format, progress);
}

Status detail::SceneArchive::loadResource(const std::string& path) {
    auto ext = path.substr(path.find_last_of('.') + 1);
    for (char& c : ext) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    struct Request {
        SceneArchive& archive;
        std::string_view format;
        Status result;
    } request{*this, ext, fail("Missing scene data")};
    auto receive = [](void* context, const char* data, std::size_t length, std::uint64_t) noexcept {
        auto& request = *static_cast<Request*>(context);
        if (!data || !length) return;
        std::string_view bytes(data, length);
        if (request.format == "asav") {
            auto payload = detail::savePayload(bytes);
            if (!payload) {
                request.result = std::unexpected(std::move(payload).error());
                return;
            }
            bytes = *payload;
        }
        // A queued scene change is committed at the end of the current frame.
        request.result = request.archive.applySnapshot(bytes, request.format, {});
    };
    if (!detail::readResource(world_, path.c_str(), receive, &request))
        return fail("Cannot read scene: " + path);
    if (!request.result) return fail("Cannot load scene " + path + ": " + request.result.error());
    return {};
}

Status detail::SceneArchive::loadGame(const std::filesystem::path& path) {
    return loadSlot(path, {});
}

}
