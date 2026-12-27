#pragma once
#include <Alpha/Contracts/MaterialRules.hpp>
#include <Alpha/Engine/Asset.hpp>
#include <Alpha/Engine/Material.hpp>
#include <Alpha/Engine/Module.hpp>
#include <Alpha/Engine/detail/FieldVisitor.hpp>
#include <Alpha/Json/Json.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <new>
#include <string_view>

namespace Alpha::Engine::MaterialDocument {
using namespace Alpha::Engine;

using Alpha::Json::Array;
using Alpha::Json::Object;
using Alpha::Json::Value;

template<class T> Status rasterField(T& field, const std::string& key, const Value& value) {
    if constexpr (std::is_enum_v<T>) {
        const auto* text = value.getIf<std::string>();
        if (!text) return fail("Expected a name for material " + key);
        const auto choice = detail::lowerCamelEnum<T>(*text);
        if (!choice) return fail("Invalid material " + key);
        field = *choice;
    } else if constexpr (std::same_as<T, bool> || std::same_as<T, std::int8_t>) {
        const auto* flag = value.getIf<bool>();
        if (!flag) return fail("Expected a boolean for material " + key);
        field = *flag;
    } else {
        static_assert(std::unsigned_integral<T>);
        std::uint64_t number;
        if (const auto* n = value.getIf<std::uint64_t>()) number = *n;
        else if (const auto* n = value.getIf<std::int64_t>(); n && *n >= 0) number = *n;
        else return fail("Expected a non-negative integer for material " + key);
        if (number > std::numeric_limits<T>::max() || (key == "colorMask" && number > 15))
            return fail("Invalid material " + key);
        field = static_cast<T>(number);
    }
    return {};
}

inline Result<RasterState> rasterState(const Value& value) {
    const auto* fields = value.getIf<Object>();
    if (!fields) return fail("Expected a raster state object");
    RasterState state;
    for (const auto& [key, entry] : *fields) {
        std::optional<Status> result;
        detail::visitFields<RasterState>([&]<auto member>(std::string_view name) {
            if (name == key) result = rasterField(state.*member, key, entry);
        });
        if (!result) return fail("Unknown material state field " + key);
        if (!*result) return std::unexpected(std::move(*result).error());
    }
    return state;
}

inline Status appendName(std::vector<std::string>& names, const Value& entry) {
    const auto* name = entry.getIf<std::string>();
    if (!name || name->empty() || name->contains('\0')) return fail("Invalid name in material list");
    if (std::ranges::find(names, *name) != names.end()) return fail("Duplicate material name: " + *name);
    names.push_back(*name);
    return {};
}

inline Status programField(auto& material, const std::string& key, const Value& value) {
    if (key == "shader") {
        const auto* path = value.getIf<std::string>();
        if (!path || path->empty() || path->contains('\0') || !MaterialRules::relativePath(*path))
            return fail("Expected a relative shader path");
        material.shader = *path;
    } else if (key == "state") {
        auto state = rasterState(value);
        if (!state) return std::unexpected(std::move(state).error());
        material.state = *state;
    } else if (key == "component" || key == "components") {
        if (!material.components.empty()) return fail("Choose either component or components");
        if (key == "component") return appendName(material.components, value);
        const auto* entries = value.getIf<Array>();
        if (!entries || entries->empty()) return fail("Expected a nonempty array of components");
        for (const auto& entry : *entries)
            if (auto status = appendName(material.components, entry); !status) return status;
    } else return fail("Unknown material variant field " + key);
    return {};
}

inline Status variants(Material& material, const Value& value) {
    const auto* entries = value.getIf<Array>();
    if (!entries || entries->empty()) return fail("Expected a nonempty array of material variants");
    for (const auto& entry : *entries) {
        const auto* fields = entry.getIf<Object>();
        if (!fields) return fail("Expected a material variant object");
        auto& variant = material.variants.emplace_back();
        for (const auto& [key, item] : *fields) {
            if (key != "requires") {
                if (auto status = programField(variant, key, item); !status) return status;
                continue;
            }
            const auto* names = item.getIf<Array>();
            if (!names) return fail("Expected an array of required material features");
            for (const auto& feature : *names) {
                if (auto status = appendName(variant.features, feature); !status) return status;
                const auto& name = variant.features.back();
                if (MaterialRules::feature(name) == MaterialRules::Feature::Unknown) return fail("Unknown material feature " + name);
            }
            if (MaterialRules::conflictingBackends(variant.features))
                return fail("Material variant cannot require both Vulkan and OpenGL");
        }
        if (variant.shader.empty()) return fail("Material variant requires a shader");
    }
    return {};
}

inline Status parameter(Material& m, const std::string& name, const Value& v) {
    using Alpha::Json::Array;
    if (!MaterialRules::parameterName(name))
        return fail("Invalid material parameter " + name);
    if (auto b = v.getIf<bool>()) return m.setBool(name, *b);
    if (auto f = v.getIf<double>()) return m.setFloat(name, float(*f));
    if (auto i = v.getIf<std::int64_t>(); i && std::in_range<int32_t>(*i)) return m.setInt(name, int32_t(*i));
    if (auto i = v.getIf<std::uint64_t>(); i && std::in_range<int32_t>(*i)) return m.setInt(name, int32_t(*i));
    if (auto path = v.getIf<std::string>(); path && MaterialRules::relativePath(*path)) return m.setTexture(name, *path);
    auto values = v.getIf<Array>();
    if (!values || values->empty()) return fail("Invalid parameter " + name);
    auto first = values->front().getIf<Array>();
    auto width = first ? first->size() : values->size();
    if (width < (first ? 1u : 2u) || width > 4) return fail("Invalid vector width for " + name);
    for (size_t row = 1; row <= (first ? values->size() : 1); ++row) {
        auto vec = first ? (*values)[row - 1].getIf<Array>() : values;
        if (!vec || vec->size() != width) return fail("Inconsistent rows for " + name);
        float n[4]{};
        for (size_t j = 0; j < width; ++j) {
            const auto& x = (*vec)[j];
            if (auto a = x.getIf<double>()) n[j] = float(*a);
            else if (auto a = x.getIf<std::int64_t>()) n[j] = float(*a);
            else if (auto a = x.getIf<std::uint64_t>()) n[j] = float(*a);
            else return fail("Expected numbers for " + name);
        }
        if (!first) {
            if (width == 2) return m.setVec2(name, n[0], n[1]);
            if (width == 3) return m.setVec3(name, n[0], n[1], n[2]);
            return m.setVec4(name, n[0], n[1], n[2], n[3]);
        }
        auto status = width == 1 ? m.setRow(name, row, n[0]) :
                      width == 2 ? m.setRow(name, row, n[0], n[1]) :
                      width == 3 ? m.setRow(name, row, n[0], n[1], n[2]) :
                                   m.setRow(name, row, n[0], n[1], n[2], n[3]);
        if (!status) return status;
    }
    return {};
}

inline Status field(Material& material, const std::string& key, const Value& value) {
    if (key == "parameters") {
        auto params = value.getIf<Alpha::Json::Object>();
        if (!params) return fail("Expected a material parameter object");
        for (const auto& [name, v] : *params)
            if (auto result = parameter(material, name, v); !result) return result;
        return {};
    }
    if (key == "variants") return variants(material, value);
    if (key == "component" || key == "components" || key == "shader" || key == "state")
        return programField(material, key, value);
    if (key == "texture" || key == "blend" || key == "filter") {
        const auto* text = value.getIf<std::string>();
        if (!text || text->contains('\0')) return fail("Expected a string for material " + key);
        if (key == "texture") {
            if (!MaterialRules::relativePath(*text)) return fail("Expected a relative texture path");
            material.texture = *text;
        } else if (key == "blend") {
            if (!detail::lowerCamelEnum<MaterialBlend>(*text)) return fail("Invalid material blend: " + *text);
            material.blend = *text;
        } else {
            if (!detail::lowerCamelEnum<MaterialFilter>(*text)) return fail("Invalid material filter: " + *text);
            material.filter = *text;
        }
        return {};
    }

    float* property = nullptr;
    detail::visitFields<Material>([&]<auto member>(std::string_view name) {
        if constexpr (std::same_as<decltype(member), float Material::*>)
            if (name == key) property = &(material.*member);
    });
    if (!property) return fail("Unknown material field " + key);
    double number;
    if (auto* real = value.getIf<double>()) number = *real;
    else if (auto* integer = value.getIf<std::int64_t>()) number = static_cast<double>(*integer);
    else if (auto* positive = value.getIf<std::uint64_t>()) number = static_cast<double>(*positive);
    else return fail("Expected a number for material " + key);
    if (!std::isfinite(number) || std::abs(number) > std::numeric_limits<float>::max())
        return fail("Material value out of range for " + key);
    if (!MaterialRules::validChannel(key, number))
        return fail("Expected a color channel in [0, 1] for material " + key);
    *property = static_cast<float>(number);
    return {};
}

inline Result<std::unique_ptr<Material>> fromJson(const Value& json) {
    const auto* fields = json.getIf<Alpha::Json::Object>();
    if (!fields) return fail("Expected a material object");
    auto material = std::unique_ptr<Material>(new (std::nothrow) Material{});
    if (!material) return fail("Cannot allocate material");
    material->filter = MaterialRules::defaultFilter;
    material->blend = MaterialRules::defaultBlend;
    for (const auto& [name, value] : *fields)
        if (auto result = field(*material, name, value); !result)
            return std::unexpected(std::move(result).error());
    if (material->shader.empty() && material->variants.empty() && !material->components.empty())
        return fail("Material components require a shader");
    if (!MaterialRules::validUV(material->offsetU, material->scaleU) ||
        !MaterialRules::validUV(material->offsetV, material->scaleV))
        return fail("Material UV range overflows");
    return material;
}

inline Result<std::unique_ptr<Material>> decode(std::span<const std::byte> bytes) {
    if (bytes.empty()) return fail("Empty material");
    auto json = Alpha::Json::Codec{}.parse({reinterpret_cast<const char*>(bytes.data()), bytes.size()});
    if (!json) return std::unexpected(std::move(json).error());
    return fromJson(*json);
}
}
