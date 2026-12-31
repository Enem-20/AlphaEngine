#pragma once

#include "Project.hpp"
#include <variant>

namespace Editor {
class InspectorField {
    friend class PlayEdits;
    using Component = Alpha::Engine::Levels::Component;
    using Property = Alpha::Engine::Levels::Property;
    struct ComponentAddress {
        std::string type, field;
        bool cameraPriority{};
        bool fov() const { return type == "Camera3D" && field == "verticalFov"; }
        bool primitiveSize() const {
            return type == "Primitive3D" && (field == "width" || field == "height" || field == "depth");
        }
    };
    using Target = std::variant<std::string Scene::*, std::string Object::*, int Scene::*,
                                int Object::*, float Object::*, double Scene::*, ComponentAddress>;
    enum class Missing { Component, Property };
    using Slot = std::variant<std::string*, int*, float*, double*, Missing>;

    Target target_;
    std::string label_;
    enum class Effect { Value, Placement, SceneUnits };
    Effect effect_{};

    explicit InspectorField(Target target, std::string label, Effect effect = Effect::Value)
        : target_(std::move(target)), label_(std::move(label)), effect_(effect) {}

    template<class Address>
    static constexpr bool sceneMember = std::is_member_object_pointer_v<Address> && std::is_invocable_v<Address, Scene&>;

    Result<Slot> slot(Selection& selection) const {
        return std::visit([&](const auto& address) -> Result<Slot> {
            using Address = std::decay_t<decltype(address)>;
            if constexpr (sceneMember<Address>) {
                return Slot{&(selection.scene().*address)};
            } else {
                auto* object = selection.object();
                if (!object) return fail("Select an object first");
                if constexpr (std::is_same_v<Address, ComponentAddress>) {
                    if (address.fov() && object->parts.legacyCamera && !object->cameraField(address.field))
                        return Slot{&object->width};
                    auto component = std::ranges::find(object->components, address.type, &Component::type);
                    if (component == object->components.end()) {
                        if (address.cameraPriority) return Slot{Missing::Component};
                        return fail("Component not found");
                    }
                    const auto property = std::ranges::find(component->fields, address.field, &Property::name);
                    if (property != component->fields.end()) {
                        if (property->text) return Slot{&*property->text};
                        return Slot{&property->value};
                    }
                    if (address.cameraPriority || address.fov()) return Slot{Missing::Property};
                    return fail("Component field not found");
                } else {
                    return Slot{&(object->*address)};
                }
            }
        }, target_);
    }

  public:
    using Value = std::variant<Missing, std::string, int, float, double>;

    static InspectorField sceneName() { return InspectorField(&Scene::name, "Scene"); }
    static InspectorField canvasWidth() { return InspectorField(&Scene::canvasWidth, "Canvas W"); }
    static InspectorField canvasHeight() { return InspectorField(&Scene::canvasHeight, "Canvas H"); }
    static InspectorField name() { return InspectorField(&Object::name, "Name"); }
    static InspectorField color() { return InspectorField(&Object::color, "Color"); }
    static InspectorField model() { return InspectorField(&Object::model, "Model"); }
    static InspectorField unitSize() { return InspectorField(&Scene::unitScale, "Unit size"); }
    static InspectorField positionX() { return InspectorField(&Object::x, "X", Effect::SceneUnits); }
    static InspectorField positionY() { return InspectorField(&Object::y, "Y", Effect::SceneUnits); }
    static InspectorField positionZ() { return InspectorField(&Object::z, "Z", Effect::SceneUnits); }
    static InspectorField width() { return InspectorField(&Object::width, "Width", Effect::SceneUnits); }
    static InspectorField height() { return InspectorField(&Object::height, "Height", Effect::SceneUnits); }
    static InspectorField depth() { return InspectorField(&Object::depth, "Depth", Effect::SceneUnits); }
    static InspectorField rotationX() { return InspectorField(&Object::rx, "Rot X", Effect::Placement); }
    static InspectorField rotationY() { return InspectorField(&Object::ry, "Rot Y", Effect::Placement); }
    static InspectorField rotationZ() { return InspectorField(&Object::rz, "Rot Z", Effect::Placement); }
    static InspectorField scaleX() { return InspectorField(&Object::scaleX, "Scale X", Effect::Placement); }
    static InspectorField scaleY() { return InspectorField(&Object::scaleY, "Scale Y", Effect::Placement); }
    static InspectorField scaleZ() { return InspectorField(&Object::scaleZ, "Scale Z", Effect::Placement); }
    static InspectorField fov() { return InspectorField(ComponentAddress{"Camera3D", "verticalFov"}, "FOV"); }
    static InspectorField priority() { return InspectorField(ComponentAddress{"Camera3D", "priority", true}, "Priority"); }
    static InspectorField component(std::string_view type, std::string_view field) {
        auto label = std::string(type) + "." + std::string(field);
        return InspectorField(ComponentAddress{std::string(type), std::string(field)}, std::move(label));
    }

    const std::string& label() const { return label_; }
    std::string hint(const Scene& scene) const {
        if (auto member = std::get_if<std::string Object::*>(&target_)) {
            if (*member == &Object::color) return "Use #RRGGBB, for example #ff8040";
            if (*member == &Object::model) return "Use models/name.obj, .fbx or .amesh (up to 95 bytes)";
            if (*member == &Object::name) return "Name must contain 1 to 31 bytes";
        }
        if (std::holds_alternative<std::string Scene::*>(target_)) return "Use a unique scene name of 1 to 31 bytes";
        if (auto member = std::get_if<int Scene::*>(&target_)) {
            int min = 1;
            for (const auto& object : scene.objects) {
                if (object.spatial()) continue;
                if (*member == &Scene::canvasWidth) min = std::max({min, object.x, object.width});
                else min = std::max({min, object.y, object.height});
            }
            return "Whole number of at least " + std::to_string(min) + " px to fit this scene";
        }
        return {};
    }
    const auto* componentAddress() const { return std::get_if<ComponentAddress>(&target_); }
private:
    float* transformAxis(Transform& transform) const {
        if (const auto* key = std::get_if<int Object::*>(&target_)) {
            if (*key == &Object::x) return &transform.position.x;
            if (*key == &Object::y) return &transform.position.y;
            if (*key == &Object::z) return &transform.position.z;
            if (*key == &Object::rx) return &transform.rotation.x;
            if (*key == &Object::ry) return &transform.rotation.y;
            if (*key == &Object::rz) return &transform.rotation.z;
        }
        if (const auto* key = std::get_if<float Object::*>(&target_)) {
            if (*key == &Object::scaleX) return &transform.scale.x;
            if (*key == &Object::scaleY) return &transform.scale.y;
            if (*key == &Object::scaleZ) return &transform.scale.z;
        }
        return nullptr;
    }
public:
    bool liveEditable() const {
        if (const auto* address = componentAddress())
            return address->type != "Primitive3D" && !address->type.starts_with("Lua/") && !address->type.starts_with("UI/");
        Transform transform;
        return transformAxis(transform) != nullptr;
    }
    Status writeTransform(Transform& live, const Scene& scene, const Object& source, const Value& value) const {
        auto* axis = transformAxis(live);
        if (!axis) return fail("Not a transform field");
        Object next;
        next.parts = source.parts;
        next.pose(source.pose());
        if (const auto* member = std::get_if<int Object::*>(&target_)) {
            const auto key = *member;
            const auto n = std::get<int>(value);
            if (!source.spatial() && key != &Object::x && key != &Object::y && key != &Object::rz)
                return fail("Unsupported 2D transform axis");
            if (sceneUnits()) {
                if (!source.spatial() && (n < 0 || n > (key == &Object::x ? scene.canvasWidth : scene.canvasHeight)))
                    return fail("Position outside canvas");
            } else if (n < -360 || n > 360) return fail("Expected -360 to 360 degrees");
            next.*key = n;
        } else {
            const auto n = std::get<float>(value);
            if (!source.spatial() || source.parts.legacyCamera || n < .0001f || n > 10000.f)
                return fail("Invalid transform scale");
            next.*std::get<float Object::*>(target_) = n;
        }
        auto transform = next.placement().transform();
        *axis = *transformAxis(transform);
        return {};
    }
    bool sceneField() const {
        return std::visit([]<class Address>(const Address&) { return sceneMember<Address>; }, target_);
    }
    bool sceneUnits() const { return effect_ == Effect::SceneUnits; }
    bool placement() const { return effect_ != Effect::Value; }
    Result<Value> displayed(Selection& selection) const {
        const auto* component = std::get_if<ComponentAddress>(&target_);
        if (component && component->primitiveSize()) {
            auto current = read(selection);
            if (!current) return fail(current.error());
            return Value{selection.scene().display(int(std::get<double>(*current)))};
        }
        if (component && component->fov() && selection.object())
            return Value{double(selection.object()->cameraFov())};
        return read(selection);
    }
    Result<Value> read(Selection& selection) const {
        auto found = slot(selection);
        if (!found) return fail(found.error());
        return std::visit([](auto address) -> Value {
            if constexpr (std::is_pointer_v<decltype(address)>) return *address;
            else return address;
        }, *found);
    }
    Result<Value> number(Selection& selection, const Value& current, double value) const {
        if (!std::isfinite(value)) return fail("Expected a number");
        const auto* component = std::get_if<ComponentAddress>(&target_);
        if (component && component->fov() && !Camera3D::validFov(value)) return fail("FOV must be 1 to 179 degrees");
        if (component && component->primitiveSize()) {
            int stored{};
            if (!selection.scene().stored(value, stored)) return fail("Value outside scene range");
            return Value{double(stored)};
        }
        if (std::holds_alternative<int>(current)) {
            int converted{};
            if (effect_ == Effect::SceneUnits && selection.object()->spatial()) {
                if (!selection.scene().stored(value, converted)) return fail("Value outside scene range");
            } else if (!Alpha::Engine::Levels::assign(converted, value)) {
                return fail("Expected an integer in range");
            }
            return Value{converted};
        }
        if (component && component->cameraPriority) {
            int priority{};
            if (!Alpha::Engine::Levels::assign(priority, value)) return fail("Expected an integer in range");
        }
        if (std::holds_alternative<float>(current)) {
            float converted{};
            if (!Alpha::Engine::Levels::assign(converted, value)) return fail("Value outside field range");
            return Value{converted};
        }
        if (std::holds_alternative<double>(current) || std::holds_alternative<Missing>(current))
            return Value{value};
        return fail("Field is not numeric");
    }
    static bool isImplicitZero(const Value& value, const Value& next) {
        const auto* number = std::get_if<double>(&next);
        return std::holds_alternative<Missing>(value) && number && *number == 0;
    }
    Result<Value> text(Selection& selection, const Value& current, std::string value) const {
        if (std::holds_alternative<std::string>(current)) return Value{std::move(value)};
        std::ranges::replace(value, ',', '.');
        double number{};
        const auto end = value.data() + value.size();
        const auto [last, error] = std::from_chars(value.data(), end, number);
        if (last != end || error != std::errc{}) return fail("Expected a number");
        return this->number(selection, current, number);
    }
    Status write(Selection& selection, const Value& value) const {
        auto found = slot(selection);
        if (!found) return fail(found.error());
        const auto* missing = std::get_if<Missing>(&value);
        if (!missing && !std::holds_alternative<Missing>(*found)) {
            std::visit([&](auto address) {
                if constexpr (std::is_pointer_v<decltype(address)>)
                    *address = std::get<std::remove_pointer_t<decltype(address)>>(value);
            }, *found);
            return {};
        }
        auto& components = selection.object()->components;
        const auto& address = std::get<ComponentAddress>(target_);
        auto component = std::ranges::find(components, address.type, &Component::type);
        if (missing) {
            if (component == components.end()) return {};
            if (*missing == Missing::Component) components.erase(component);
            else std::erase_if(component->fields, [&](const auto& field) { return field.name == address.field; });
        } else if (component == components.end()) {
            components.push_back({address.type, {{address.field, std::get<double>(value)}}});
        } else {
            component->fields.push_back({address.field, std::get<double>(value)});
        }
        return {};
    }
};
}
