#pragma once

#include "SceneComposition.hpp"

#include <Alpha/Engine/Camera3D.hpp>
#include <Alpha/Engine/MeshLod.hpp>
#include <algorithm>
#include <charconv>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Alpha::Engine::Authoring {
template<class Layout>
struct SceneObject {
    using Component = typename Layout::Component;
    using Renderer = SceneParts::Renderer;
    std::string name;
    SceneParts parts{};
    int x{}, y{}, width{}, height{};
    std::string color;
    int z{}, depth{100}, rx{}, ry{}, rz{};
    std::vector<Component> components{};
    int id{}, parent{};
    std::string material{};
    std::string origin{};
    float scaleX{1}, scaleY{1}, scaleZ{1};
    std::string model{};
    int originNode{};
    std::vector<std::string> originOverrides{};
    std::vector<int> originPath{};

    int originKey(std::size_t depth) const {
        if (!depth) return originNode;
        return depth <= originPath.size() ? originPath[originPath.size() - depth] : 0;
    }
    void exposeOrigin(std::size_t depth) {
        if (!depth) return;
        originNode = originKey(depth);
        originPath.resize(depth < originPath.size() ? originPath.size() - depth : 0);
        if (!originNode) originOverrides.clear();
    }
    void bindOrigin(const SceneObject& source) {
        originPath = source.originPath;
        if (source.originNode) originPath.push_back(source.originNode);
        originNode = source.id;
        originOverrides.clear();
    }
    struct Pose {
        int x, y, z, width, height, depth, rx, ry, rz;
        float scaleX, scaleY, scaleZ;
    };
    Pose pose() const { return {x, y, z, width, height, depth, rx, ry, rz, scaleX, scaleY, scaleZ}; }
    void pose(const Pose& value) {
        x = value.x;
        y = value.y;
        z = value.z;
        width = value.width;
        height = value.height;
        depth = value.depth;
        rx = value.rx;
        ry = value.ry;
        rz = value.rz;
        scaleX = value.scaleX;
        scaleY = value.scaleY;
        scaleZ = value.scaleZ;
    }
    using DocumentForm = SceneComposition<Layout>;
    DocumentForm documentForm() const { return DocumentForm::capture(*this); }
    Status readDocumentForm(DocumentForm form) {
        SceneObject next;
        if (auto status = std::move(form).apply(next); !status) return status;
        *this = std::move(next);
        return {};
    }
    bool spatial() const { return parts.spatial; }
    bool renderable() const { return parts.renderer != Renderer::None; }
    const char* transformType() const { return spatial() ? "Transform3D" : "Transform2D"; }
    const char* rendererName() const {
        switch (parts.renderer) {
            case Renderer::Rectangle: return "Rectangle";
            case Renderer::Primitive: return "Primitive3D";
            case Renderer::Mesh: return "MeshRenderer";
            default: return "";
        }
    }
    std::string rendererType() const { return rendererName(); }
    std::string_view legacyRole() const {
        switch (parts.renderer) {
            case Renderer::Rectangle: return "Rectangle";
            case Renderer::Primitive: return parts.shape;
            case Renderer::Mesh: return "Model";
            default: return parts.legacyCamera ? "Camera" : spatial() ? "Empty3D" : "Empty2D";
        }
    }
    void selectRenderer(std::string_view type) {
        parts.renderer = type == "Rectangle" ? Renderer::Rectangle : type == "MeshRenderer" ? Renderer::Mesh :
                         type == "Primitive3D" ? Renderer::Primitive : Renderer::None;
        parts.shape = "Cube";
    }
    static MeshLevels<std::string> modelLevels(const Component& component) {
        MeshLevels<std::string> levels;
        for (const auto& field : component.fields) {
            if (field.text) {
                if (field.text->empty()) continue;
                if (field.name == "medium") levels.medium = &*field.text;
                if (field.name == "distant") levels.distant = &*field.text;
            } else {
                if (field.name == "mediumDistance") levels.mediumDistance = float(field.value);
                if (field.name == "distantDistance") levels.distantDistance = float(field.value);
                if (field.name == "radius") levels.radius = float(field.value);
            }
        }
        return levels;
    }
    MeshLevels<std::string> meshLevels() const {
        if (parts.renderer == Renderer::Mesh)
            for (const auto& component : components)
                if (component.type == "MeshLod") return modelLevels(component);
        return {};
    }
    const std::string& modelAt(const auto& eye, float focal=1.732050808f) const {
        const auto levels=meshLevels();
        if (!levels.medium && !levels.distant) return model;
        return levels.select(model, placement().transform(), eye, focal);
    }
    const Component* extraPrimitive() const {
        if (parts.renderer == Renderer::Mesh)
            for (const auto& c : components)
                if (c.type == "Primitive3D") return &c;
        return nullptr;
    }
    bool builtIn(std::string_view type) const {
        return type == transformType() || (renderable() && type == rendererName());
    }
    bool hasCamera() const {
        return parts.legacyCamera || std::ranges::any_of(components, [](const auto& c) { return c.type == "Camera3D"; });
    }
    unsigned bits(std::string_view type, std::string_view key, unsigned initial) const {
        for (const auto& component : components)
            if (component.type == type)
                for (const auto& property : component.fields)
                    if (property.name == key) {
                        unsigned value{};
                        return !property.text && Layout::assign(value, property.value) ? value : initial;
                    }
        return initial;
    }
    unsigned cameraMask() const { return bits("CameraView", "mask", ~0u); }
    unsigned channel() const { return bits("CameraView", "channel", 0); }
    unsigned renderMask() const { return bits("RenderLayer", "visible", 1) ? bits("RenderMask", "bits", 1) : 0; }
    const auto* cameraField(std::string_view name) const {
        using Field = typename decltype(Component::fields)::value_type;
        for (const auto& component : components)
            if (component.type == "Camera3D")
                for (const auto& field : component.fields)
                    if (field.name == name) return &field;
        return static_cast<const Field*>(nullptr);
    }
    int cameraPriority() const {
        int result{};
        if (const auto* field = cameraField("priority")) Layout::assign(result, field->value);
        return result;
    }
    float cameraFov() const {
        if (const auto* field = cameraField("verticalFov")) return float(field->value);
        return parts.legacyCamera ? float(width) : Camera3D{}.verticalFov;
    }
    void setCameraPriority(int priority) {
        auto it = std::ranges::find(components, std::string_view("Camera3D"), &Component::type);
        if (it == components.end())
            components.push_back({"Camera3D", {{"priority", double(priority)}}});
        else {
            for (auto& field : it->fields)
                if (field.name == "priority") {
                    field.value = priority;
                    return;
                }
            it->fields.push_back({"priority", double(priority)});
        }
    }

    unsigned rgb() const { return parseColor(color); }
    static unsigned parseColor(std::string_view color) {
        unsigned result{};
        if (color.size() != 7 || color[0] != '#')
            return ~0u;
        auto end = color.data() + color.size();
        auto parsed = std::from_chars(color.data() + 1, end, result, 16);
        return parsed.ec == std::errc{} && parsed.ptr == end ? result : ~0u;
    }

    typename Layout::Placement placement() const {
        using Role = typename Layout::Role;
        auto tint = rgb();
        auto kind = parts.renderer == Renderer::Mesh ? Role::Model :
                    parts.renderer == Renderer::Rectangle ? Role::Rectangle :
                    parts.renderer == Renderer::Primitive ? (parts.shape == "Pyramid" ? Role::Pyramid : Role::Cube) :
                    parts.legacyCamera ? Role::Camera : spatial() ? Role::Empty3D : Role::Empty2D;
        typename Layout::Placement result{name.c_str(),
                kind,
                float(x),
                float(y),
                {float(width), float(height), std::uint8_t(tint >> 16), std::uint8_t(tint >> 8),
                 std::uint8_t(tint)},
                float(z),
                float(depth),
                {float(rx), float(ry), float(rz)},
                {scaleX, scaleY, scaleZ},
                -1,
                material.c_str(),
                components.data(),
                unsigned(components.size()), model.empty() ? nullptr : model.c_str()};
        if (const auto* extra = extraPrimitive()) {
            ScenePrimitive part;
            if (DocumentForm::read(part, *extra))
                result.secondary = {part.parts.shape == "Pyramid" ? Role::Pyramid : Role::Cube,
                                    {float(part.width), float(part.height), float(part.depth)},
                                    parseColor(part.color), extra->material.c_str()};
        }
        return result;
    }
};
}
