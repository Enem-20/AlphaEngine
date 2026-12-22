#include "BuiltinCodec.hpp"

namespace Alpha::Engine::detail {
namespace {

struct Material024 {
    static constexpr auto type = Material::type;
    std::string source, texture;
    float r, g, b, a, offsetU, offsetV, scaleU, scaleV;
    std::string blend, filter;
};

struct Material028 {
    static constexpr auto type = Material::type;
    std::string source, texture;
    float r, g, b, a, offsetU, offsetV, scaleU, scaleV;
    std::string blend, filter, shader;
    std::vector<std::string> components;
};

struct Material032 {
    static constexpr auto type = Material::type;
    struct Parameter {
        std::string name;
        MaterialParameter::Kind kind;
        std::array<float, 4> numbers;
        std::int32_t integer;
        std::string path;
    };
    std::string source, texture;
    float r, g, b, a, offsetU, offsetV, scaleU, scaleV;
    std::string blend, filter, shader;
    std::vector<std::string> components;
    std::vector<Parameter> parameters;
};

template<class Previous>
Result<void*> upgrade(Result<Previous> old) {
    if (!old) return std::unexpected(std::move(old).error());
    auto* result = new (std::nothrow) Material{
        std::move(old->source), std::move(old->texture), old->r, old->g, old->b, old->a,
        old->offsetU, old->offsetV, old->scaleU, old->scaleV, std::move(old->blend), std::move(old->filter)};
    if (!result) return fail("Cannot upgrade material");
    if constexpr (!std::same_as<Previous, Material024>) {
        result->shader = std::move(old->shader);
        result->components = std::move(old->components);
    }
    if constexpr (std::same_as<Previous, Material032>) {
        for (auto& field : old->parameters)
            result->parameters.push_back({std::move(field.name), field.kind, field.numbers, field.integer,
                                          std::move(field.path)});
    }
    return result;
}

}

template<> ComponentCodec builtinCodec<Material>() {
    auto codec = componentCodec<Material>();
    codec.decode = [](std::string_view bytes) -> Result<void*> {
        static const auto oldHeader = binary::header<Material024>();
        if (bytes.starts_with(oldHeader)) return upgrade(deserialize<Material024>(bytes));
        static const auto previousHeader = binary::header<Material028>();
        if (bytes.starts_with(previousHeader)) return upgrade(deserialize<Material028>(bytes));
        static const auto header032 = binary::header<Material032>();
        if (bytes.starts_with(header032)) return upgrade(deserialize<Material032>(bytes));
        return componentCodec<Material>().decode(bytes);
    };
#if ALPHA_DOCUMENT_FORMATS
    codec.fromDocument = [](const Value& node) -> Result<void*> {
        if (!node.find("shader") && !node.find("components")) return upgrade(fromValue<Material024>(node));
        if (!node.find("parameters")) return upgrade(fromValue<Material028>(node));
        if (!node.find("variants") && !node.find("state")) return upgrade(fromValue<Material032>(node));
        return componentCodec<Material>().fromDocument(node);
    };
#endif
    return codec;
}

}
