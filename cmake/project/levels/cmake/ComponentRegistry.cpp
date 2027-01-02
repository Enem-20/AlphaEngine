#include "ComponentReflection.hpp"
#if ALPHA_EDITOR || ALPHA_SCENE_NETWORK
#include "SceneNetwork.hpp"
#include <cstdlib>
#endif
#include <cstring>

namespace Gameplay::Layout {
#if ALPHA_EDITOR || ALPHA_SCENE_NETWORK
#if !ALPHA_EDITOR && !defined(__ANDROID__)
static Status readNetworkEnvironment(NetworkSession& settings) {
    if (const auto* value = std::getenv("ALPHA_NETWORK_ROLE")) {
        const std::string_view role = value;
        if (role == "offline") settings.role = 0;
        else if (role == "server") settings.role = 1;
        else if (role == "client") settings.role = 2;
        else return fail("ALPHA_NETWORK_ROLE must be offline, server or client");
    }
    if (const auto* value = std::getenv("ALPHA_NETWORK_ADDRESS"))
        if (!assignText(settings.address, value)) return fail("Invalid ALPHA_NETWORK_ADDRESS");
    if (const auto* value = std::getenv("ALPHA_NETWORK_PORT"))
        if (!parseInteger(settings.port, value)) return fail("Invalid ALPHA_NETWORK_PORT");
    if (const auto* value = std::getenv("ALPHA_NETWORK_PLAYER"))
        if (!parseInteger(settings.player, value)) return fail("Invalid ALPHA_NETWORK_PLAYER");
    return {};
}
#endif

Status ReplicaLayout::describe(const Level& level) {
    for (unsigned i = 0; i < level.count; ++i) {
        const auto& placement = level.objects[i];
        for (unsigned j = 0; j < placement.componentCount; ++j) {
            if (std::strcmp(placement.components[j].name(), "NetworkPrefab")) continue;
            if (placement.parent >= 0) return fail("NetworkPrefab must be a root object");
            if (!level.sourceIds) return fail("Missing network template source IDs");
            if (!data_) {
                data_ = std::make_unique<Data>();
                data_->templates.resize(level.count);
            }
            data_->templates[i] = 1;
        }
    }
    if (!data_) return {};
    // Mark the complete forest before running any component constructors.
    // The source file may place descendants before their parents.
    std::vector<int> order(level.count);
    std::vector<unsigned char> marks(level.count);
    if (!hierarchyOrder(int(level.count), [&](int i) { return level.objects[i].parent; }, marks, order))
        return fail("Invalid network prefab hierarchy");
    for (auto i : order) {
        const auto parent = level.objects[i].parent;
        if (parent >= 0 && prototype(unsigned(parent))) data_->templates[i] = 1;
        if (!prototype(i)) continue;
        const auto id = level.sourceIds[i];
        // Share the level's immutable table when available. Unindexed levels
        // only need the subset of IDs belonging to prefab members.
        if (!id || (level.sourceIndex ? level.sourceSlot(id) != unsigned(i)
                                      : !data_->sources.emplace(id, unsigned(i)).second))
            return fail("Network prefab members require unique nonzero source IDs");
    }
    return {};
}

Status SceneNetwork::prepare(Runtime& runtime, const Level& level, std::span<const Id> ids,
                             const SceneNetwork& previous, const std::optional<NetworkSession>& settingsOverride,
                             const Net::SceneCredentials* credentials, const ReplicaLayout& layout,
                             PredictionSettings simulation) {
    if (simulation.step)
        if (auto s = prediction_.simulator(simulation.schema, simulation.step); !s) return s;
    NetworkSession* settings{};
    for (unsigned i = 0; i < ids.size(); ++i) {
        if (!ids[i]) {
            // A streamed slot can be absent on one peer and resident on another.
            // Omitting its fields would silently change the packet layout.
            if (layout.prototype(i)) return fail("Network prefab members require a persistent template");
            const auto& slot = level.objects[i];
            for (unsigned j = 0; j < slot.componentCount; ++j) {
                const std::string_view type = slot.components[j].name();
                if (type == "NetworkIdentity" || type == "NetworkTransform" ||
                    type == "NetworkAnimator" || type == "NetworkSession" ||
                    type == "NetworkPrefab" || type == "NetworkPrediction")
                    return fail("Network components require a persistent scene object");
            }
            continue;
        }
        auto* object = runtime.findObject(ids[i]);
        if (!object) return fail("Missing object while binding scene replication");
        if (auto* session = object->getComponent<NetworkSession>()) {
            if (layout.prototype(i)) return fail("NetworkSession must be outside a NetworkPrefab");
            if (settings) return fail("Only one NetworkSession is allowed per scene");
            settings = session;
        }
        const auto& placement = level.objects[i];
        unsigned parentId{};
        if (layout.prototype(i) && placement.parent >= 0) {
            auto* parent = runtime.findObject(ids[placement.parent]);
            if (!parent) return fail("Missing network template parent");
            const auto* identity = parent->getComponent<NetworkIdentity>();
            parentId = identity && identity->networkId ? identity->networkId : level.sourceIds[placement.parent];
        }
        const unsigned sourceId = level.sourceIds ? level.sourceIds[i] : 0;
        if (auto s = prediction_.add(*object, sourceId, parentId); !s) return s;
        if (auto s = bindReplication(plan_, *object, sourceId, parentId); !s) return s;
    }
    if (auto s = plan_.finalize(); !s) return s;
    if (!settings) return {};
    if (settingsOverride) *settings = *settingsOverride;
#if !ALPHA_EDITOR && !defined(__ANDROID__)
    else if (auto s = readNetworkEnvironment(*settings); !s) return s;
#endif
    if (!settings->valid()) return fail("Invalid NetworkSession role, IPv4 address, port, player or tick rate");
    if (!settings->role) return {};
    if (!plan_.bytes()) return fail("NetworkSession requires at least one replicated field");
    client_ = settings->role == 2;
    if (auto s = session_.open(*settings, prediction_.schema(plan_.schema(), settings->tickRate),
                               plan_.bytes(), &previous.session_, credentials); !s) return s;
#if ALPHA_PLAY_MODULE
    if (simulation.host) return session_.reserveHost();
#endif
    return {};
}
#endif

Status configure(const Component& spec, GameObject* object) {
    const char* name = spec.name();
    const bool screen = std::strncmp(name, "UI/", 3) == 0;
    if (screen || std::strncmp(name, "Lua/", 4) == 0) {
#if ALPHA_NO_SCENE_LUA
        return fail("Lua is disabled in game.features.cmake");
#else
        const char* path = name + (screen ? 3 : 4);
        auto length = std::strlen(path);
        if (spec.size() || length <= 4 || *path == '/' || std::strstr(path, "..") ||
            std::strpbrk(path, "\\:") ||
            (std::strcmp(path + length - 4, ".lua") &&
             (!screen || length <= 5 || std::strcmp(path + length - 5, ".json"))))
            return fail("Invalid script or UI path");
        if (object && !screen) {
            auto script = object->addBehaviour("Lua", path);
            if (!script)
                return fail(script.error());
        }
        return {};
#endif
    }
    Status result{};
    bool known = false;
    componentTypes([&]<class T>(const char* type) {
        if (std::strcmp(name, type))
            return;
        known = true;
        T value{};
        if constexpr (std::is_same_v<T, Camera3D>)
            if (object)
                if (auto* lens = object->getComponent<Camera3D>()) value = *lens;
        unsigned matched = 0;
        properties(value, [&](const char* key, auto& field) {
            for (unsigned i = 0; i < spec.size(); ++i) {
                const auto& entry = spec.fields[i];
                if (!entry.matches(key))
                    continue;
                if (setProperty(field, entry))
                    ++matched;
                break;
            }
        });
        if (matched != spec.size()) {
            result = fail("Invalid or duplicate component field");
            return;
        }
        if constexpr (requires { Alpha::Engine::lightFields(value, [](auto,auto&){}); }) {
            if (!value.valid()) {
                result = fail("Invalid 3D lighting parameters. Check RGB, range, cone angles and fractions");
                return;
            }
        }
        if constexpr (requires { Alpha::Engine::audioFields(value, [](auto,auto&){}); }) {
            if (!value.valid()) {
                result = fail("Invalid spatial audio parameters. Check volume, pitch, distance, group and wall dimensions");
                return;
            }
        }
        if constexpr (requires { T::editorFields(value, [](auto&&...) {}); value.valid(); }) {
            if (!value.valid()) {
                result = fail("Invalid simulation component parameters");
                return;
            }
        }
        if constexpr (std::is_same_v<T, Alpha::Engine::Physics::ColliderSize>) {
            if (!value.valid()) {
                result = fail("ColliderSize dimensions must be nonnegative (0 = inherit)");
                return;
            }
        }
        if constexpr (std::is_same_v<T, Alpha::Engine::Physics::CharacterController3D>) {
            if (!value.valid()) {
                result = fail("CharacterController3D requires height >= diameter, 0 < skin < radius, slope in [0, 90) and nonnegative step and snap");
                return;
            }
        }
        if constexpr (std::is_same_v<T, Alpha::Engine::RenderQuality>) {
            if (!value.valid()) {
                result = fail("Invalid RenderQuality. Use 0 or a power of two from 32 to 2048 for shadowSize and 1 to 4 cascades");
                return;
            }
        }
        if constexpr (std::is_same_v<T, MeshLod>) {
            if (!value.valid()) {
                result = fail("MeshLod needs a nonnegative bounds radius and increasing positive distances");
                return;
            }
        }
        if constexpr (std::is_same_v<T, Camera3D>) {
            if (!Camera3D::validFov(value.verticalFov)) {
                result = fail("FOV must be 1 to 179 degrees");
                return;
            }
            if (object)
                if (auto* lens = object->getComponent<Camera3D>()) {
                    *lens = value;
                    return;
                }
        }
        if (object) {
            auto added = object->addComponent(value);
            if (!added) {
                result = fail(added.error());
                return;
            }
            if constexpr (requires { (*added)->onSceneCreate(*object); })
                (*added)->onSceneCreate(*object);
        }
    });
    if (!known)
        return fail("Unknown scene component");
    return result;
}
}
