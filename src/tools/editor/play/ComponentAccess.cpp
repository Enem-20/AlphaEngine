#include "ComponentAccess.hpp"
#include <ComponentReflection.hpp>
#include <Alpha/Engine/Authoring/ComponentGroup.hpp>
#include <Alpha/Engine/Authoring/PropertyAccess.hpp>
#include <algorithm>
#include <cmath>
#include <limits>

namespace Editor {
namespace {
template<class Target> const char* referenceType() {
    using namespace Alpha::Engine;
    using Type = std::remove_cv_t<Target>;
    if constexpr (std::is_same_v<Type, Transform>) return "Transform";
    if constexpr (std::is_same_v<Type, Rectangle>) return "Rectangle";
    if constexpr (std::is_same_v<Type, MeshRenderer>) return "MeshRenderer";
    if constexpr (std::is_same_v<Type, Levels::Primitive3D>) return "Primitive3D";
    if constexpr (std::is_same_v<Type, Material>) return "Material";
    const char* result = "Unregistered";
    Gameplay::Layout::componentTypes([&]<class T>(const char* name) {
        if constexpr (std::is_same_v<Type, T>) result = name;
    });
    return result;
}
}

void describeReferences(std::vector<ComponentSource>& types) {
    Gameplay::Layout::componentTypes([&]<class T>(const char* name) {
        T defaults{};
        ComponentSource* source{};
        Gameplay::Layout::properties(defaults, [&]<class Value>(const char* key, Value&) {
            if constexpr (Alpha::Engine::SceneReference<Value>) {
                if (!source) {
                    source = &types.emplace_back();
                    source->value.type = name;
                }
                source->objectReferences.emplace_back(key);
            }
        });
    });
}

void describeComponents(std::vector<ComponentSource>& types) {
    Gameplay::Layout::componentTypes([&]<class T>(const char* name) {
        auto& entry = types.emplace_back();
        entry.value.type = name;
        entry.editorGroup = Alpha::Engine::Authoring::componentGroup<T>();
        auto choice = [&](const char* field, double value, const char* label) {
            auto found = std::ranges::find_if(entry.choices, [&](const auto& item) {
                return item.field == field && item.value == value;
            });
            if (found == entry.choices.end()) entry.choices.push_back({field, label, value});
            else found->label = label;
        };
        T defaults{};
        Gameplay::Layout::properties(defaults, [&]<class Value>(const char* key, Value& value) {
            using Limits = std::numeric_limits<Value>;
            if constexpr (Alpha::Engine::SceneReference<Value>) {
                entry.value.fields.push_back({key, double(value.id)});
                entry.objectReferences.emplace_back(key);
                if constexpr (Alpha::Engine::isComponentRef<Value>)
                    entry.componentReferences.push_back({key, referenceType<typename Value::Component>()});
            } else if constexpr (Gameplay::Layout::textProperty<Value>) {
                entry.value.fields.push_back({key, 0, Gameplay::Layout::propertyText(value)});
            } else if constexpr (std::is_arithmetic_v<Value> || std::is_enum_v<Value>) {
                entry.value.fields.push_back({key, double(value)});
#if ALPHA_HAS_STATIC_REFLECTION
                if constexpr (std::is_enum_v<Value>) {
                    Alpha::Engine::Authoring::visitEnumerators<Value>([&]<Value item>(const char* label) {
                        choice(key, double(item), label);
                    });
                    return;
                }
#endif
                if constexpr (std::is_same_v<Value, bool>) {
                    choice(key, 0, "Off");
                    choice(key, 1, "On");
                    return;
                }
                if (std::is_same_v<T, Alpha::Engine::Camera3D> && std::string_view(key) == "verticalFov")
                    entry.numbers.push_back({key, 1, 179, false});
                else if (std::is_same_v<T, Alpha::Engine::SplitScreen> &&
                         (std::string_view(key) == "firstPlayer" || std::string_view(key) == "secondPlayer"))
                    entry.numbers.push_back({key, 0, 7, true});
                else if (std::is_same_v<T, Alpha::Engine::NetworkSession> && std::string_view(key) == "tickRate")
                    entry.numbers.push_back({key, 1, 120, true});
                else if (std::is_same_v<T, Alpha::Engine::NetworkSession> && std::string_view(key) == "port")
                    entry.numbers.push_back({key, 0, 65535, true});
                else if ((std::is_same_v<T, Alpha::Engine::NetworkSession> ||
                          std::is_same_v<T, Alpha::Engine::NetworkPrediction>) && std::string_view(key) == "player")
                    entry.numbers.push_back({key, 1, 8, true});
                else if (std::is_same_v<T, Alpha::Engine::NetworkPrediction> && std::string_view(key) == "speed")
                    entry.numbers.push_back({key, 0, 100000, false});
                else if (std::is_same_v<T, Alpha::Engine::NetworkPrefab>)
                    entry.numbers.push_back({key, 1, Alpha::Engine::NetworkPrefab::maxCapacity, true});
                else
                    entry.numbers.push_back({key, double(Limits::lowest()), double((Limits::max)()), std::is_integral_v<Value>});
            }
        });
        if constexpr (requires { T::editorChoices(choice); }) T::editorChoices(choice);
        Gameplay::Layout::replicatedFields<T>([&](std::string_view field) {
            entry.replicable.push_back(entry.value.type + "." + std::string(field));
        });
#if ALPHA_HAS_STATIC_REFLECTION
        constexpr auto location = std::meta::source_location_of(^^T);
        entry.path = std::filesystem::path(location.file_name()).lexically_proximate(ALPHA_PROJECT_ROOT).generic_string();
        entry.line = location.line();
#else
        const auto header = std::filesystem::path("src/components") / (std::string(name) + ".hpp");
        entry.path = std::filesystem::exists(std::filesystem::path(ALPHA_PROJECT_ROOT) / header)
            ? header.generic_string() : "src/components/SceneComponents.hpp";
#endif
    });
}

PlayApi::Status validateComponent(const PlayApi::Component& component) {
    return Gameplay::Layout::configure(component, nullptr);
}

namespace {
bool visitProperty(Alpha::Engine::GameObject* live, const PlayApi::Component& component,
                   const Alpha::Engine::Levels::Property& property, auto visit) {
    if (!live) return false;
    bool result = false;
    Gameplay::Layout::componentTypes([&]<class T>(const char* name) {
        if (component.type != name) return;
        if (auto* state = live->getComponent<T>())
            Gameplay::Layout::properties(*state, [&](const char* key, auto& data) {
                if (property.name == key) result = visit(data);
            });
    });
    return result;
}
}

double readProperty(Alpha::Engine::GameObject* live, const PlayApi::Component& component,
                    const Alpha::Engine::Levels::Property& property) {
    auto value = property.value;
    visitProperty(live, component, property, [&]<class T>(const T& data) {
        if constexpr (Alpha::Engine::SceneReference<T>) value = data.id;
        else if constexpr (std::is_enum_v<T> || std::is_arithmetic_v<T>) value = double(data);
        return true;
    });
    return value;
}

std::string readTextProperty(Alpha::Engine::GameObject* live, const PlayApi::Component& component,
                             const Alpha::Engine::Levels::Property& property) {
    std::string value;
    if (visitProperty(live, component, property, [&]<class T>(const T& data) {
        if constexpr (Gameplay::Layout::textProperty<T>) {
            value = Gameplay::Layout::propertyText(data);
            return true;
        } else return false;
    })) return value;
    return property.text.value_or("");
}

bool writeProperty(Alpha::Engine::GameObject* live, const PlayApi::Component& component,
                   const Alpha::Engine::Levels::Property& property) {
    if (component.type == "Camera3D" && property.name == "verticalFov" &&
        !Alpha::Engine::Camera3D::validFov(property.value)) return false;
    return visitProperty(live, component, property, [&](auto& data) {
        return Gameplay::Layout::setProperty(data, property);
    });
}
}
