#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Json/Json.hpp>
#include <algorithm>
#include <concepts>
#include <type_traits>
#include <string>
#include <vector>

namespace Alpha::Engine::Authoring {
struct SceneSchema {
    static std::string_view prerequisite(std::string_view type) {
        if (type == "CharacterLocomotion") return "CharacterMotor";
        if (type == "CameraRig3D") return "Camera3D";
        return {};
    }
    static bool supports(const auto& object, std::string_view type) {
        if (requiresSpatialObject(type) && (!object.spatial() || (object.parts.legacyCamera && type != "CameraRig3D")))
            return false;
        const auto need = prerequisite(type);
        if (need == "Camera3D") return object.hasCamera();
        return need.empty() || std::ranges::any_of(object.components, [=](auto& c) { return c.type == need; });
    }
    static bool requiresSpatialObject(std::string_view type) {
        return type == "CharacterController3D" || type == "CharacterMotor" || type == "CharacterLocomotion" ||
               type == "CameraRig3D" || type == "CameraShot3D" || type == "CameraZone3D" || type == "MotionLink" ||
               type == "AdaptiveUpdate" || type == "CharacterLod" || type == "NavLink" || type == "NavObstacle";
    }
    static bool transform(std::string_view type) { return type == "Transform2D" || type == "Transform3D"; }
    static bool renderer(std::string_view type) {
        return type == "Rectangle" || type == "Primitive3D" || type == "MeshRenderer";
    }

    static Status upgrade(Alpha::Json::Object& item) {
        if (!item.contains("role")) return {};
        item.try_emplace("material", "");
        item.try_emplace("components", Alpha::Json::Array{});
        for (auto key : {"scaleX", "scaleY", "scaleZ"}) item.try_emplace(key, 1.0);
        if (auto status = convert(item); !status) return status;
        for (auto key : {"role", "x", "y", "z", "rx", "ry", "rz", "width", "height", "depth", "color",
                         "scaleX", "scaleY", "scaleZ", "material", "model"})
            item.erase(key);
        return {};
    }

  private:
    static Status convert(Alpha::Json::Object& item) {
        using namespace Alpha::Json;
        using Object = Alpha::Json::Object;
        auto found = item.find("role");
        auto* role = found->second.getIf<std::string>();
        auto* list = item.at("components").getIf<Array>();
        if (!role || !list) return fail("Expected scene object and components");
        for (const auto& component : *list) {
            const auto* type = component.find("type");
            const auto* key = type ? type->getIf<std::string>() : nullptr;
            if (key && (transform(*key) || renderer(*key))) return fail("Ambiguous scene component");
        }
        const bool flat = *role == "Rectangle" || *role == "Empty2D";
        auto add = [&](const char* type, std::initializer_list<const char*> keys, bool painted = false) -> Status {
            Array fields;
            for (auto key : keys) {
                auto value = item.find(key);
                if (value == item.end()) return fail(std::string("Missing object field ") + key);
                fields.emplace_back(Object{{"name", key}, {"value", value->second}});
            }
            if (*role == "Cube" || *role == "Pyramid")
                if (painted) fields.emplace_back(Object{{"name", "shape"}, {"value", *role}});
            list->emplace_back(Object{{"type", type}, {"fields", std::move(fields)},
                                      {"material", painted ? item.at("material") : Value("")}});
            return {};
        };
        if (flat) {
            item.try_emplace("rz", 0);
            if (auto s = add("Transform2D", {"x", "y", "rz"}); !s) return s;
            if (*role == "Empty2D") return {};
            return add("Rectangle", {"width", "height", "color"}, true);
        }
        if (*role == "Empty3D") {
            // Legacy placements multiply the transform scale by the size in
            // centimetres, even for an invisible floor without a renderer.
            auto axis = [&](const char* size, const char* scale) {
                auto dimension = item.find(size);
                if (dimension == item.end()) return true;
                const auto* cm = dimension->second.getIf<std::int64_t>();
                if (!cm || *cm < 1 || *cm > 10000) return false;
                auto& factor = item.at(scale);
                const auto* f = factor.getIf<double>();
                const auto* n = factor.getIf<std::int64_t>();
                if (!f && !n) return false;
                factor = *cm * .01 * (f ? *f : double(*n));
                return true;
            };
            if (!axis("width", "scaleX") || !axis("height", "scaleY") || !axis("depth", "scaleZ"))
                return fail("Invalid Empty3D dimensions");
        }
        if (auto s = add("Transform3D", {"x", "y", "z", "rx", "ry", "rz", "scaleX", "scaleY", "scaleZ"}); !s)
            return s;
        if (*role == "Empty3D") return {};
        if (*role == "Model") return add("MeshRenderer", {"width", "height", "depth", "color", "model"}, true);
        if (*role == "Cube" || *role == "Pyramid")
            return add("Primitive3D", {"width", "height", "depth", "color"}, true);
        if (*role != "Camera" || !item.contains("width")) return fail("Unknown object type");
        for (auto& component : *list) {
            auto* type = component.find("type");
            if (!type || *type != "Camera3D") continue;
            auto* data = component.getIf<Object>();
            if (!data || !data->contains("fields")) return fail("Missing camera fields");
            auto* fields = data->at("fields").getIf<Array>();
            if (!fields) return fail("Invalid camera fields");
            for (const auto& field : *fields)
                if (const auto* key = field.find("name"); key && *key == "verticalFov") return {};
            fields->emplace_back(Object{{"name", "verticalFov"}, {"value", item.at("width")}});
            return {};
        }
        list->emplace_back(Object{{"type", "Camera3D"}, {"material", ""},
                                  {"fields", Array{Object{{"name", "verticalFov"}, {"value", item.at("width")}}}}});
        return {};
    }
};

struct SceneParts {
    enum class Renderer : unsigned char { None, Rectangle, Primitive, Mesh };
    bool spatial{true}, legacyCamera{};
    Renderer renderer{};
    std::string shape{"Cube"};
    SceneParts() = default;
    SceneParts(std::string_view preset) {
        spatial = preset != "Rectangle" && preset != "Empty2D";
        legacyCamera = preset == "Camera";
        if (preset == "Rectangle") renderer = Renderer::Rectangle;
        if (preset == "Model") renderer = Renderer::Mesh;
        if (preset == "Cube" || preset == "Pyramid") {
            renderer = Renderer::Primitive;
            shape = preset;
        }
    }
    SceneParts(const char* preset) : SceneParts(std::string_view(preset)) {}
    SceneParts(const std::string& preset) : SceneParts(std::string_view(preset)) {}
    bool operator==(const SceneParts&) const = default;
};

struct ScenePrimitive {
    int width{100}, height{100}, depth{100};
    std::string color{"#ffffff"};
    SceneParts parts{"Cube"};
};

template<class Layout>
struct SceneComposition {
    using Component = typename Layout::Component;
    std::string name;
    int id{}, parent{};
    std::string origin;
    int originNode{};
    std::vector<std::string> originOverrides;
    std::vector<int> originPath;
    std::vector<Component> components;

    static void visit(auto& o, std::string_view type, auto field) {
        if constexpr (requires { o.x; }) {
            if (SceneSchema::transform(type)) {
                field("x", o.x, 0);
                field("y", o.y, 0);
                field("rz", o.rz, 0);
                if (type == "Transform3D") {
                    field("z", o.z, 0);
                    field("rx", o.rx, 0);
                    field("ry", o.ry, 0);
                    field("scaleX", o.scaleX, 1.f);
                    field("scaleY", o.scaleY, 1.f);
                    field("scaleZ", o.scaleZ, 1.f);
                }
                return;
            }
        }
        const int unit = type == "Rectangle" ? 1 : 100;
        field("width", o.width, unit);
        field("height", o.height, unit);
        field("color", o.color, "#ffffff");
        if (type != "Rectangle") field("depth", o.depth, unit);
        if constexpr (requires { o.model; })
            if (type == "MeshRenderer") field("model", o.model, "");
        if (type == "Primitive3D") field("shape", o.parts.shape, "Cube");
    }
    static void write(const auto& o, Component& c, bool expanded = false) {
        visit(o, c.type, [&](const char* key, const auto& value, auto initial) {
            if (!expanded && value == initial) return;
            if constexpr (std::same_as<std::remove_cvref_t<decltype(value)>, std::string>)
                c.fields.push_back({key, 0, value});
            else c.fields.push_back({key, double(value)});
        });
    }
    static bool read(auto& o, const Component& c) {
        std::size_t matched{};
        visit(o, c.type, [&](const char* key, auto& target, auto initial) {
            target = initial;
            auto it = std::ranges::find_if(c.fields, [&](auto& f) { return f.name == key; });
            if (it == c.fields.end()) return;
            using T = std::remove_reference_t<decltype(target)>;
            if constexpr (std::same_as<T, std::string>) {
                if (!it->text) return;
                target = *it->text;
            } else {
                if (it->text || !Layout::assign(target, it->value)) return;
            }
            ++matched;
        });
        return matched == c.fields.size();
    }

  public:
    static SceneComposition capture(const auto& o) {
        SceneComposition result{o.name, o.id, o.parent, o.origin, o.originNode, o.originOverrides, o.originPath, {}};
        auto& list = result.components;
        list.reserve(o.components.size() + 2);
        write(o, list.emplace_back(o.transformType()));
        if (o.renderable()) {
            auto& shape = list.emplace_back(o.rendererType());
            shape.material = o.material;
            write(o, shape);
        }
        list.insert(list.end(), o.components.begin(), o.components.end());
        if (o.parts.legacyCamera && !o.cameraField("verticalFov")) {
            auto lens = std::ranges::find(list, std::string_view("Camera3D"), &Component::type);
            auto& camera = lens == list.end() ? list.emplace_back("Camera3D") : *lens;
            camera.fields.push_back({"verticalFov", double(o.width)});
        }
        return result;
    }

    Status apply(auto& o) && {
        o.name = std::move(name);
        o.id = id;
        o.parent = parent;
        o.origin = std::move(origin);
        o.originNode = originNode;
        o.originOverrides = std::move(originOverrides);
        o.originPath = std::move(originPath);
        Component *pose{}, *shape{}, *primitive{};
        for (auto& c : components) {
            if (SceneSchema::transform(c.type)) {
                if (pose || !c.material.empty()) return fail("Invalid or duplicate transform");
                pose = &c;
            } else if (c.type == "Primitive3D") {
                if (primitive) return fail("Duplicate Primitive3D");
                primitive = &c;
            } else if (SceneSchema::renderer(c.type)) {
                if (shape) return fail("Duplicate scene renderer");
                shape = &c;
            } else {
                // Older surfaces need the default in their field list so that
                // the inspector can edit it without removing the component.
                if (c.type=="Surface3D" && std::ranges::none_of(c.fields,[](auto& field) {
                    return field.name=="alphaCutoff";
                })) c.fields.push_back({"alphaCutoff",0});
                o.components.push_back(std::move(c));
            }
        }
        if (!pose) return fail("Missing transform on " + o.name);
        const bool flat = pose->type == "Transform2D";
        if ((shape && flat != (shape->type == "Rectangle")) || (primitive && flat))
            return fail("Incompatible transform and renderer");
        o.parts.spatial = !flat;
        o.width = o.height = flat ? 1 : 100;
        o.color = "#ffffff";
        if (!read(o, *pose)) return fail("Invalid transform fields on " + o.name);
        if (shape && primitive) {
            ScenePrimitive part;
            if (!read(part, *primitive) || (part.parts.shape != "Cube" && part.parts.shape != "Pyramid"))
                return fail("Invalid Primitive3D on " + o.name);
            auto& extra = o.components.emplace_back("Primitive3D");
            extra.material = std::move(primitive->material);
            write(part, extra, true);
        } else if (!shape) shape = primitive;
        if (!shape) return {};
        o.selectRenderer(shape->type);
        o.material = std::move(shape->material);
        if (!read(o, *shape) || (shape->type == "Primitive3D" && o.parts.shape != "Cube" && o.parts.shape != "Pyramid") ||
            (shape->type == "MeshRenderer" && o.model.empty()))
            return fail("Invalid renderer fields on " + o.name);
        return {};
    }
};
}
