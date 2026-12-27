#include "ComponentAccess.hpp"
#include <ComponentReflection.hpp>
#include <cmath>
#include <limits>

namespace Editor {
void describeComponents(std::vector<ComponentSource>& types) {
    Gameplay::Layout::componentTypes([&]<class T>(const char* name) {
        auto& entry = types.emplace_back();
        entry.value.type = name;
        T defaults{};
        Gameplay::Layout::properties(defaults, [&](const char* key, auto value) {
            using Value = decltype(value);
            using Limits = std::numeric_limits<Value>;
            entry.value.fields.push_back({key, double(value)});
            double upper = double((Limits::max)());
            if constexpr (std::is_integral_v<Value> && sizeof(Value) >= 8)
                upper = std::nextafter(upper, 0.);
            entry.numbers.push_back({key, double(Limits::lowest()), upper, std::is_integral_v<Value>});
        });
        auto choice = [&](const char* field, double value, const char* label) {
            entry.choices.push_back({field, label, value});
        };
        if constexpr (requires { T::editorChoices(choice); }) T::editorChoices(choice);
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
    visitProperty(live, component, property, [&](auto data) {
        value = double(data);
        return true;
    });
    return value;
}

bool writeProperty(Alpha::Engine::GameObject* live, const PlayApi::Component& component,
                   const Alpha::Engine::Levels::Property& property) {
    return visitProperty(live, component, property, [&](auto& data) {
        return Gameplay::Layout::assign(data, property.value);
    });
}
}
