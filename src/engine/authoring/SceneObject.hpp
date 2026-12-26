#pragma once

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
    std::string name, role;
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
    bool spatial() const { return role == "Model" || role == "Cube" || role == "Camera" || role == "Pyramid"; }
    int cameraPriority() const {
        int priority{};
        for (const auto& component : components)
            if (component.type == "Camera3D")
                for (const auto& field : component.fields)
                    if (field.name == "priority") Layout::assign(priority, field.value);
        return priority;
    }
    void setCameraPriority(int priority) {
        auto it = std::ranges::find(components, std::string_view("Camera3D"), &Component::type);
        if (it == components.end())
            components.push_back({"Camera3D", {{"priority", double(priority)}}});
        else
            it->fields = {{"priority", double(priority)}};
    }

    unsigned rgb() const {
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
        auto kind = role == "Camera"  ? Role::Camera
                    : role == "Cube"    ? Role::Cube
                    : role == "Model"   ? Role::Model
                    : role == "Pyramid" ? Role::Pyramid
                                        : Role::Rectangle;
        return {name.c_str(),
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
    }
};
}
