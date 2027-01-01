#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Contracts/Reflection.hpp>
#include <Alpha/Contracts/ResourceRef.hpp>
#include <cfloat>
#include <cstdint>
#include <initializer_list>
#if !ALPHA_PS1
#include <algorithm>
#include <array>
#include <cmath>
#include <compare>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#endif

namespace Alpha::Engine::material_storage {

#if ALPHA_PS1
using View = detail::SharedKey;
template<unsigned N> using Text = packed::Text<N>;
template<class T, unsigned N, bool pooled = false> using List = packed::List<T, N, pooled>;
#else
using View = std::string_view;
template<unsigned> using Text = std::string;
template<class T, unsigned, bool = false> using List = std::vector<T>;
#endif
#if __has_include(<array>)
using Numbers = std::array<float, 4>;
#else
using Numbers = packed::Numbers;
#endif
#if __has_include(<optional>)
template<class T> using Optional = std::optional<T>;
#else
template<class T> using Optional = packed::Option<T>;
#endif
using Name = Text<32>;
using Path = Text<100>;
using Names = List<Name, 4>;

inline bool valid(const auto& value) noexcept {
    if constexpr (requires { value.valid(); }) return value.valid();
    else if constexpr (requires { value.c_str(); }) return value.find('\0') == value.npos;
    else return true;
}

inline bool names(const auto& list) noexcept {
    if (!valid(list)) return false;
    for (const auto& name : list) if (!valid(name)) return false;
    return true;
}

inline bool fits(View text, const auto& storage) noexcept {
    if (text.empty() || text.size() > storage.max_size()) return false;
    for (std::size_t i = 0; i < text.size(); ++i) if (!text[i]) return false;
    return true;
}

template<class List>
bool append(List& list, typename List::value_type value) {
    if constexpr (requires { list.try_push_back(value); }) return list.try_push_back(static_cast<typename List::value_type&&>(value));
    else {
        list.push_back(static_cast<typename List::value_type&&>(value));
        return true;
    }
}

inline bool resize(auto& list, std::size_t size) {
    if (size > list.max_size()) return false;
    list.resize(size);
    return list.size() == size;
}

inline bool finite(float v) noexcept {
    return v >= -FLT_MAX && v <= FLT_MAX;
}

}

namespace Alpha::Engine {

enum class MaterialBlend : std::uint8_t { Alpha, Additive, Opaque, Premultiplied, Multiply, Screen };
enum class CullMode : std::uint8_t { None, Front, Back };
enum class Compare : std::uint8_t { Auto, Never, Less, Equal, LessEqual, Greater, NotEqual, GreaterEqual, Always, Off };
enum class StencilOp : std::uint8_t { Keep, Zero, Replace, Increment, Decrement, Invert, IncrementWrap, DecrementWrap };

struct RasterState {
    CullMode cull{};
    Compare depth{}, stencil = Compare::Off;
    StencilOp fail{}, depthFail{}, pass{};
    std::int8_t depthWrite = -1;
    std::uint8_t reference{}, readMask = 255, writeMask = 255, colorMask = 15;
    bool clockwise{}, wireframe{};
    bool operator==(const RasterState&) const = default;
#if !ALPHA_PS1
    auto operator<=>(const RasterState&) const = default;
#endif
};

enum class MaterialFilter : std::uint8_t { Linear, Nearest };

struct RenderTexture {
    static constexpr auto type = "Alpha.RenderTexture.v1";
    material_storage::Name target;
};

struct RenderLayer {
    static constexpr auto type = "Alpha.RenderLayer.v1";
    material_storage::Name name = "default";
    bool visible = true;
};

struct GraphicsProfile {
    static constexpr auto type = "Alpha.GraphicsProfile.v1";
    struct Override {
        material_storage::Name name;
        bool enabled = true;
        material_storage::Optional<material_storage::Numbers> params;
        bool operator==(const Override&) const = default;
    };

    material_storage::Path source = "graphics.json";
    bool postProcessing = true;
    int priority{};
    material_storage::List<Override, 8> overrides;

    bool allowsEffect(material_storage::View name) const noexcept {
        for (const auto& setting : overrides) if (setting.name == name) return setting.enabled;
        return true;
    }
    [[nodiscard]] Status setEffectEnabled(material_storage::View name, bool enabled) {
        auto* setting = edit(name);
        if (!setting) return fail("Invalid effect name or too many overrides");
        setting->enabled = enabled;
        return {};
    }
    [[nodiscard]] Status setEffectParams(material_storage::View name, float x, float y, float z, float w) {
        for (float value : {x,y,z,w}) if (!material_storage::finite(value))
            return fail("Non-finite effect parameters");
        auto* setting = edit(name);
        if (!setting) return fail("Invalid effect name or too many overrides");
        setting->params.emplace() = material_storage::Numbers{x, y, z, w};
        return {};
    }
    void resetEffect(material_storage::View name) {
        std::size_t keep{};
        for (const auto& setting : overrides)
            if (!(setting.name == name)) {
                if (&setting != &overrides[keep]) overrides[keep] = setting;
                ++keep;
            }
        overrides.resize(keep);
    }

private:
    Override* edit(material_storage::View name) {
        if (!material_storage::fits(name, material_storage::Name{})) return nullptr;
        for (auto& setting : overrides) if (setting.name == name) return &setting;
        if (!material_storage::append(overrides, {material_storage::Name(name)})) return nullptr;
        return &overrides.back();
    }
};

struct MaterialVariant {
    material_storage::Path shader;
    material_storage::Names features;
    material_storage::Names components;
    material_storage::Optional<RasterState> state;
    bool operator==(const MaterialVariant&) const = default;
#if !ALPHA_PS1
    auto operator<=>(const MaterialVariant&) const = default;
#endif
};

struct MaterialParameter {
    enum class Kind { Float, Int, Bool, Vec2, Vec3, Vec4, Texture };
    material_storage::Name name;
    Kind kind{};
    material_storage::Numbers numbers{};
    std::int32_t integer{};
    material_storage::Path path;
    material_storage::List<float, 16> rows;
    bool operator==(const MaterialParameter&) const = default;
};

struct Material {
    static constexpr auto type = "Alpha.Material.v1";
    static constexpr auto assetType = "Material";
    material_storage::Path source, texture;
    float r = 1, g = 1, b = 1, a = 1;
    float offsetU = 0, offsetV = 0, scaleU = 1, scaleV = 1;
    material_storage::Text<16> blend, filter;
    material_storage::Path shader;
    material_storage::List<material_storage::Name, 4, true> components;
    material_storage::List<MaterialParameter, 8, true> parameters;
    material_storage::Optional<RasterState> state;
    material_storage::List<MaterialVariant, 2, true> variants;

    [[nodiscard]] static Material from(MaterialRef ref) {
        return Material{.source = static_cast<material_storage::Path&&>(ref.path)};
    }
    [[nodiscard]] static Material textured(TextureRef ref) {
        return Material{.texture = static_cast<material_storage::Path&&>(ref.path)};
    }
    [[nodiscard]] static Material shaded(ShaderRef ref) {
        return Material{.shader = static_cast<material_storage::Path&&>(ref.path)};
    }
    [[nodiscard]] AssetRefView<Material> sourceRef() const & noexcept { return {source}; }
    [[nodiscard]] AssetRefView<Texture> textureRef() const & noexcept { return {texture}; }
    [[nodiscard]] AssetRefView<ShaderSource> shaderRef() const & noexcept { return {shader}; }
    AssetRefView<Material> sourceRef() const && = delete;
    AssetRefView<Texture> textureRef() const && = delete;
    AssetRefView<ShaderSource> shaderRef() const && = delete;

    [[nodiscard]] bool valid() const noexcept {
        using material_storage::names;
        if (!material_storage::valid(source) || !material_storage::valid(texture) ||
            !material_storage::valid(shader) || !material_storage::valid(blend) ||
            !material_storage::valid(filter) || !names(components) ||
            !material_storage::valid(parameters) || !material_storage::valid(variants)) return false;
        for (const auto& p : parameters)
            if (!material_storage::valid(p.name) || !material_storage::valid(p.path) ||
                !material_storage::valid(p.rows) || p.kind > MaterialParameter::Kind::Texture) return false;
        for (const auto& v : variants)
            if (!material_storage::valid(v.shader) || !names(v.components) || !names(v.features)) return false;
        return true;
    }

    [[nodiscard]] Status setDepth(Compare test, bool write) {
        if (test > Compare::Off) return fail("Invalid depth comparison");
        auto& s = raster();
        s.depth = test;
        s.depthWrite = write;
        return {};
    }
    void setWireframe(bool enabled) { raster().wireframe = enabled; }
    void setCull(CullMode mode, bool clockwise) {
        auto& s = raster();
        s.cull = mode;
        s.clockwise = clockwise;
    }
    void setStencil(Compare test, std::uint8_t ref, StencilOp pass, StencilOp fail, StencilOp depthFail) {
        auto& s = raster();
        s.stencil = test;
        s.reference = ref;
        s.pass = pass;
        s.fail = fail;
        s.depthFail = depthFail;
    }
    void setMasks(std::uint8_t color, std::uint8_t read, std::uint8_t write) {
        auto& s = raster();
        s.colorMask = color;
        s.readMask = read;
        s.writeMask = write;
    }
    void resetState() { state.reset(); }
    [[nodiscard]] Status addVariant(material_storage::View path, material_storage::View feature) {
        if (!material_storage::fits(path, shader) || !material_storage::fits(feature, material_storage::Name{}))
            return fail("Invalid material variant");
        if (!material_storage::append(variants, {material_storage::Path(path), {material_storage::Name(feature)}}))
            return fail("Material variant storage exhausted");
        return {};
    }
    void clearVariants() { variants.clear(); }
    [[nodiscard]] Status setRow(material_storage::View name, std::size_t row, float x) {
        return putRow(name, row, MaterialParameter::Kind::Float, {x});
    }
    [[nodiscard]] Status setRow(material_storage::View name, std::size_t row, float x, float y) {
        return putRow(name, row, MaterialParameter::Kind::Vec2, {x, y});
    }
    [[nodiscard]] Status setRow(material_storage::View name, std::size_t row, float x, float y, float z) {
        return putRow(name, row, MaterialParameter::Kind::Vec3, {x, y, z});
    }
    [[nodiscard]] Status setRow(material_storage::View name, std::size_t row, float x, float y, float z, float w) {
        return putRow(name, row, MaterialParameter::Kind::Vec4, {x, y, z, w});
    }

    [[nodiscard]] Status setFloat(material_storage::View name, float x) {
        return set(name, MaterialParameter::Kind::Float, {x});
    }
    [[nodiscard]] Status setInt(material_storage::View name, std::int32_t x) {
        return set(name, MaterialParameter::Kind::Int, {}, x);
    }
    [[nodiscard]] Status setBool(material_storage::View name, bool x) {
        return set(name, MaterialParameter::Kind::Bool, {}, x);
    }
    [[nodiscard]] Status setVec2(material_storage::View name, float x, float y) {
        return set(name, MaterialParameter::Kind::Vec2, {x,y});
    }
    [[nodiscard]] Status setVec3(material_storage::View name, float x, float y, float z) {
        return set(name, MaterialParameter::Kind::Vec3, {x,y,z});
    }
    [[nodiscard]] Status setVec4(material_storage::View name, float x, float y, float z, float w) {
        return set(name, MaterialParameter::Kind::Vec4, {x,y,z,w});
    }
    [[nodiscard]] Status bindTexture(material_storage::View name, const TextureRef& ref) {
        return bindTexture(name, ref.view());
    }
    [[nodiscard]] Status bindTexture(material_storage::View name, AssetRefView<Texture> ref) {
        return setTexture(name, ref.path);
    }
    [[nodiscard]] Status setTexture(material_storage::View name, material_storage::View path) {
        if (!material_storage::fits(path, texture)) return fail("Invalid texture path");
        if (name == "albedo") {
            texture = path;
            return {};
        }
        return set(name, MaterialParameter::Kind::Texture, {}, 0, path);
    }
    void resetParameter(material_storage::View name) {
        if (name == "albedo") texture.clear();
        else {
            std::size_t keep{};
            for (std::size_t i = 0; i < parameters.size(); ++i) {
                if (parameters[i].name == name) continue;
                if (keep != i) parameters[keep] = static_cast<MaterialParameter&&>(parameters[i]);
                ++keep;
            }
            parameters.resize(keep);
        }
    }
    void clearParameters() { parameters.clear(); }

private:
    RasterState& raster() { return state ? *state : state.emplace(); }
    MaterialParameter* findParameter(material_storage::View name) {
        for (auto& p : parameters) if (p.name == name) return &p;
        return nullptr;
    }
    Status putRow(material_storage::View name, std::size_t row, MaterialParameter::Kind kind,
                  std::initializer_list<float> values) {
        if (!row) return fail("Rows start at one");
        for (float v : values) if (!material_storage::finite(v)) return fail("Non-finite material row");
        auto* p = findParameter(name);
        if (!p) {
            if (row != 1) return fail("Set the first material row before appending");
            if (auto result = set(name, kind, {}); !result) return result;
            p = &parameters.back();
        }
        if (p->kind != kind) return fail("Material row type mismatch");
        const auto count = p->rows.size() / values.size();
        if (row > count + 1) return fail("Material rows must be contiguous");
        if (row > count && !material_storage::resize(p->rows, row * values.size()))
            return fail("Material row storage exhausted");
        auto i = (row - 1) * values.size();
        for (auto value : values) p->rows[i++] = value;
        return {};
    }
    Status set(material_storage::View name, MaterialParameter::Kind kind, const material_storage::Numbers& numbers,
               std::int32_t integer = 0, material_storage::View path = {}) {
        if (name.empty() || name.size() > 255 || name.size() > material_storage::Name{}.max_size() || name == "albedo")
            return fail("Invalid material parameter name");
        for (std::size_t i = 0; i < name.size(); ++i) {
            const char c = name[i];
            if (!(c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (i && c >= '0' && c <= '9')))
                return fail("Invalid material parameter name");
        }
        for (auto f : numbers) if (!material_storage::finite(f)) return fail("Non-finite material parameter");
        auto* p = findParameter(name);
        if (!p) {
            if (!material_storage::append(parameters, {material_storage::Name(name), kind, numbers,
                                                        integer, material_storage::Path(path), {}}))
                return fail("Material parameter storage exhausted");
            return {};
        }
        p->rows.clear();
        p->kind = kind;
        p->numbers = numbers;
        p->integer = integer;
        p->path = path;
        return {};
    }
};

}

