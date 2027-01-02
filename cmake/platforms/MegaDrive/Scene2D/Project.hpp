#pragma once
#include "Bake.hpp"

namespace Scene2D {
inline bool identifier(std::string_view s) {
    constexpr std::string_view first = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_";
    return !s.empty() && first.find(s.front()) != first.npos &&
           s.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789") == s.npos;
}

inline std::vector<std::string> names(const Value& project, const char* key) {
    std::vector<std::string> result;
    if (project.find(key)) for (auto& value : list(project, key)) {
        const auto* name = value.getIf<std::string>();
        require(name && identifier(*name) && std::ranges::find(result, *name) == result.end(),
                std::string("Invalid or duplicate entry in ") + key);
        result.push_back(*name);
    }
    return result;
}

inline std::string literal(double value) {
    char buffer[48];
    auto result = std::to_chars(buffer, buffer + sizeof(buffer), value, std::chars_format::general);
    require(result.ec == std::errc{} && std::isfinite(value), "Invalid field value");
    return std::string(buffer, result.ptr) + (std::find_if(buffer, result.ptr, [](char c) {
        return c == '.' || c == 'e' || c == 'E';
    }) == result.ptr ? ".0" : "");
}

inline std::string componentCode(const Value& part, const std::string& type) {
    std::string record = "Gameplay::Components::" + type;
    std::string named, designated;
    std::set<std::string> keys;
    if (part.find("fields")) for (const auto& field : list(part, "fields")) {
        auto key = text(field, "name");
        auto* value = field.find("value");
        require(identifier(key) && keys.insert(key).second && value, "Invalid field " + type + "." + key);
        require(value->getIf<bool>() || value->getIf<double>() || value->getIf<std::int64_t>(),
                "Expected scalar field " + type + "." + key);
        auto numberText = literal(number(*value));
        if (!named.empty()) named += ",";
        named += "MD::project::Field<\"" + key + "\">{" + numberText + "}";
        designated += "." + key + "=MD::project::scalar<decltype(" + record + "::" + key + ")>(" + numberText + "),";
    }
    return "\n#if ALPHA_HAS_STATIC_REFLECTION\nMD::project::component<" + record + ">(" + named +
           ")\n#else\n" + record + "{" + designated + "}\n#endif\n";
}

// Produce typed initializers, never a runtime schema or a JSON reader.
// Only the C++ compiler knows field types and the order of declared members.
inline std::string projectCode(const Scene& scene, const Bake& bake, const std::string& name, const Value& project) {
    const auto components = names(project, "components");
    const auto systems = names(project, "systems");
    const auto baked = names(project, "baked");
    const auto actors = names(project, "actors");
    for (auto& type : names(project, "omitted")) {
        auto has = [&](const auto& group) { return std::ranges::find(group, type) != group.end(); };
        require(!has(components) && !has(baked) && !has(actors), "Conflicting omitted / " + type);
    }
    const auto limit = get(project, "capacity", 65535);
    require(limit >= 1 && limit <= 65535 && std::floor(limit) == limit, "Invalid project capacity");
    std::string code = "#include <Alpha/Engine/ProjectScene.hpp>\n";
    for (const auto& c : components) code += "#include \"components/" + c + ".hpp\"\n";
    for (const auto& s : systems) code += "#include \"systems/" + s + ".hpp\"\n";
    code += "namespace " + name + " {\nusing Plan = MD::project::Plan<";
    for (unsigned i = 0; i < systems.size(); ++i) code += (i ? ", Gameplay::" : "Gameplay::") + systems[i];
    code += ">;\nstatic_assert(Plan::checkComponents<";
    for (unsigned i = 0; i < components.size(); ++i)
        code += (i ? ", Gameplay::Components::" : "Gameplay::Components::") + components[i];
    code += ">());\ninline constexpr auto authored = MD::project::Records{std::tuple{\n";
    unsigned count{};
    for (const auto& o : scene.objects) {
        std::string values;
        if (o.data.find("components")) for (const auto& type : components) {
            if (const auto* part = o.component(type)) {
                require(std::ranges::count_if(list(o.data,"components"), [&](const auto& c) {
                    return text(c, "type") == type;
                }) == 1, "Duplicate " + type + " on object " + std::to_string(o.id));
                values += "," + componentCode(*part, type);
            }
        }
        const bool actor = std::ranges::any_of(bake.actors, [&](const auto& a) { return a.id == o.id; });
        if (values.empty() && !actor) continue;
        if (count++) code += ",\n";
        require(count <= limit, "Mega Drive object capacity exceeded on " + text(o.data, "name"));
        code += "MD::project::entity<" + std::to_string(o.id) + "u>(Alpha::Engine::Transform{{float(" +
            literal(o.x) + "),float(" + literal(o.y) + "),float(" + literal(get(o.data, "z")) + ")}}" + values + ")";
    }
    code += "}};\ninline constexpr auto initial = Plan::initializeScene(authored);\n}\n";
    return code;
}
}
