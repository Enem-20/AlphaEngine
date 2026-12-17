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

namespace {
using namespace Alpha::Engine;

bool relativeTexture(std::string_view path) {
    if (path.empty()) return true;
    if (path.front() == '/' || path.front() == '\\' || (path.size() >= 2 && path[1] == ':')) return false;
    for (;;) {
        auto end = path.find_first_of("/\\");
        if (path.substr(0, end) == "..") return false;
        if (end == path.npos) return true;
        path.remove_prefix(end + 1);
    }
}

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

Result<RasterState> rasterState(const Value& value) {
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

Status appendName(std::vector<std::string>& names, const Value& entry) {
    const auto* name = entry.getIf<std::string>();
    if (!name || name->empty() || name->contains('\0')) return fail("Invalid name in material list");
    if (std::ranges::find(names, *name) != names.end()) return fail("Duplicate material name: " + *name);
    names.push_back(*name);
    return {};
}

Status programField(auto& material, const std::string& key, const Value& value) {
    if (key == "shader") {
        const auto* path = value.getIf<std::string>();
        if (!path || path->empty() || path->contains('\0') || !relativeTexture(*path))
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

Status variants(Material& material, const Value& value) {
    const auto* entries = value.getIf<Array>();
    if (!entries || entries->empty()) return fail("Expected a nonempty array of material variants");
    constexpr std::string_view features[]{"vulkan", "opengl", "compute", "geometry", "tessellation",
                                         "wireframe", "stencil"};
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
                if (!std::ranges::contains(features, name)) return fail("Unknown material feature " + name);
            }
            if (std::ranges::contains(variant.features, std::string_view("vulkan")) &&
                std::ranges::contains(variant.features, std::string_view("opengl")))
                return fail("Material variant cannot require both Vulkan and OpenGL");
        }
        if (variant.shader.empty()) return fail("Material variant requires a shader");
    }
    return {};
}

Status field(Material& material, const std::string& key, const Value& value) {
    if (key == "variants") return variants(material, value);
    if (key == "component" || key == "components" || key == "shader" || key == "state")
        return programField(material, key, value);
    if (key == "texture" || key == "blend" || key == "filter") {
        const auto* text = value.getIf<std::string>();
        if (!text || text->contains('\0')) return fail("Expected a string for material " + key);
        if (key == "texture") {
            if (!relativeTexture(*text)) return fail("Expected a relative texture path");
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
    if (key.size() == 1 && std::string_view("rgba").contains(key.front()) && (number < 0 || number > 1))
        return fail("Expected a color channel in [0, 1] for material " + key);
    *property = static_cast<float>(number);
    return {};
}

Result<std::unique_ptr<Material>> decode(std::span<const std::byte> bytes) {
    if (bytes.empty()) return fail("Empty material");
    auto json = Alpha::Json::Codec{}.parse({reinterpret_cast<const char*>(bytes.data()), bytes.size()});
    if (!json) return std::unexpected(std::move(json).error());
    const auto* fields = json->getIf<Alpha::Json::Object>();
    if (!fields) return fail("Expected a material object");
    auto material = std::unique_ptr<Material>(new (std::nothrow) Material{});
    if (!material) return fail("Cannot allocate material");
    material->filter = "linear";
    material->blend = "alpha";
    for (const auto& [name, value] : *fields)
        if (auto result = field(*material, name, value); !result)
            return std::unexpected(std::move(result).error());
    if (material->shader.empty() && material->variants.empty() && !material->components.empty())
        return fail("Material components require a shader");
    if (!std::isfinite(material->offsetU + material->scaleU) ||
        !std::isfinite(material->offsetV + material->scaleV))
        return fail("Material UV range overflows");
    return material;
}

constexpr AssetModule assets{assetDecoder<decode>(".mat")};
}
