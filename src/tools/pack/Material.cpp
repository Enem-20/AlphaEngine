#include "Pack.hpp"
#include <Alpha/Contracts/Material.hpp>
#include <meta>

namespace pack {
namespace {
namespace engine = Alpha::Engine;

const std::string& text(const Value& v, bool empty = false) {
    auto& s = as<std::string>(v);
    if ((!empty && s.empty()) || s.contains('\0')) error("Invalid material string");
    return s;
}

std::string path(const Value& v, bool empty = false) {
    auto raw = text(v, empty);
    std::replace(raw.begin(), raw.end(), '\\', '/');
    if (raw.starts_with('/') || raw.contains(':')) error("Expected a relative asset path");
    std::string result;
    for (auto part : raw | std::views::split('/')) {
        View s(part);
        if (s == "..") error("Parent traversal in asset path");
        if (s.empty() || s == ".") continue;
        if (!result.empty()) result += '/';
        result += s;
    }
    if (result.empty() && !raw.empty()) error("Missing asset filename");
    return result;
}

double number(const Value& v) {
    double n;
    if (auto* f = v.getIf<double>())
        n = *f;
    else
        n = as<std::int64_t>(v);
    if (!(std::abs(n) <= FLT_MAX)) error("Expected a finite float");
    return n;
}

std::string real(double n) {
    char data[64];
    auto end = std::to_chars(data, data + sizeof(data), double(float(n)), std::chars_format::general).ptr;
    std::string s(data, end);
    return s + (s.find_first_of(".e") == s.npos ? ".0f" : "f");
}

template <class T> std::string enumerator(View wire) {
    static constexpr auto options = std::define_static_array(std::meta::enumerators_of(^^T));
    template for (constexpr auto option : options) {
        constexpr auto name = std::meta::identifier_of(option);
        if (wire.size() == name.size() && wire.front() == name.front() + 'a' - 'A' && wire.substr(1) == name.substr(1))
            return std::string(name);
    }
    error("Invalid material option " + std::string(wire));
}

void raster(const std::string& target, const Value& state, Names& lines) {
    lines.push_back(target + ".state.emplace();");
    static constexpr auto members = std::define_static_array(
        std::meta::nonstatic_data_members_of(^^engine::RasterState, std::meta::access_context::unprivileged()));
    for (auto& [name, input] : as<Object>(state)) {
        std::string member = target + ".state->" + name, value;
        template for (constexpr auto field : members) {
            if (name == std::meta::identifier_of(field)) {
                using T = [:std::meta::type_of(field):];
                if constexpr (std::is_enum_v<T>)
                    value = "decltype(" + member + ")::" + enumerator<T>(text(input));
                else if constexpr (std::same_as<T, bool> || std::meta::identifier_of(field) == "depthWrite")
                    value = as<bool>(input) ? "true" : "false";
                else {
                    auto n = as<std::int64_t>(input);
                    if (n < 0 || n > (name == "colorMask" ? 15 : 255)) error("Invalid " + name);
                    value = std::to_string(n);
                }
            }
        }
        if (value.empty()) error("Unknown raster property " + name);
        lines.push_back(member + " = " + value + ";");
    }
}

Names names(const Value& list) {
    Names result;
    for (auto& item : as<Array>(list)) {
        auto& name = text(item);
        if (std::ranges::contains(result, name)) error("Duplicate material name");
        result.push_back(name);
    }
    return result;
}

Names program(const std::string& target, const Value& value, Names& lines) {
    auto* shader = value.find("shader");
    if (shader) lines.push_back(target + ".shader = " + literal(path(*shader)) + ";");
    Names components;
    if (auto* list = value.find("components")) {
        if (value.find("component")) error("Choose either component or components");
        components = names(*list);
        if (components.empty()) error("Empty component list");
    } else if (auto* one = value.find("component"))
        components.push_back(text(*one));
    if (!components.empty() && !shader && !value.find("variants")) error("Material components require a shader");
    for (auto& name : components)
        lines.push_back(target + ".components.push_back(" + literal(name) + ");");
    if (auto* state = value.find("state")) raster(target, *state, lines);
    return components;
}

void parameter(const std::string& name, const Value& value, Names& lines) {
    if (name.empty() || std::isdigit((unsigned char)name[0]) ||
        name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789") != name.npos)
        error("Invalid material parameter " + name);
    auto call = [&](std::string fn, std::string args) {
        lines.push_back("if (auto status = m." + fn + "(" + literal(name) + ", " + args +
                        "); !status) return fail(status.error());");
    };
    if (auto* b = value.getIf<bool>())
        call("setBool", *b ? "true" : "false");
    else if (auto* i = value.getIf<std::int64_t>()) {
        if (*i < INT32_MIN || *i > INT32_MAX) error("Material integer out of range");
        call("setInt", std::to_string(*i));
    } else if (value.getIf<double>())
        call("setFloat", real(number(value)));
    else if (value.getIf<std::string>())
        call("setTexture", literal(path(value)));
    else {
        auto& items = as<Array>(value);
        auto numbers = [](const Array& row) {
            std::string args;
            for (auto& item : row) {
                if (!args.empty()) args += ", ";
                args += real(number(item));
            }
            return args;
        };
        if (items.empty()) error("Empty parameter");
        if (auto* first = items.front().getIf<Array>()) {
            unsigned i = 0;
            for (auto& item : items) {
                auto& row = as<Array>(item);
                if (row.empty() || row.size() > 4 || row.size() != first->size()) error("Invalid row width");
                call("setRow", std::to_string(i++) + ", " + numbers(row));
            }
        } else {
            if (items.size() < 2 || items.size() > 4) error("Invalid vector width");
            call("setVec" + std::to_string(items.size()), numbers(items));
        }
    }
}
}

Material describe(const fs::path& file) {
    Names order;
    auto parsed = Codec{}.parseWithOrder(read(file), "parameters", order);
    if (!parsed) error(parsed.error());
    const auto& value = *parsed;
    Material result;
    auto& lines = result.lines;
    auto blend = value.find("blend") ? text(*value.find("blend")) : "alpha";
    auto filter = value.find("filter") ? text(*value.find("filter")) : "linear";
    enumerator<engine::MaterialBlend>(blend);
    enumerator<engine::MaterialFilter>(filter);
    lines = {"m.blend = \"" + blend + "\";", "m.filter = \"" + filter + "\";"};
    if (auto* texture = value.find("texture")) {
        result.texture = path(*texture, true);
        if (!result.texture.empty()) lines.push_back("m.texture = " + literal(result.texture) + ";");
    }
    std::set<View> allowed{"component", "components", "shader",     "state",   "texture",
                           "blend",     "filter",     "parameters", "variants"};
    static constexpr auto members = std::define_static_array(
        std::meta::nonstatic_data_members_of(^^engine::Material, std::meta::access_context::unprivileged()));
    template for (constexpr auto field : members) {
        if constexpr (std::meta::type_of(field) == ^^float) {
            constexpr auto name = std::meta::identifier_of(field);
            allowed.insert(name);
            if (auto* v = value.find(name)) {
                double n = number(*v);
                if (name.size() == 1 && (n < 0 || n > 1)) error("Invalid color channel");
                lines.push_back("m." + std::string(name) + " = " + real(n) + ";");
            }
        }
    }
    for (auto& [name, _] : as<Object>(value))
        if (!allowed.contains(name)) error("Unknown material property " + name);
    for (char axis : {'U', 'V'}) {
        auto* off = value.find("offset"s + axis);
        auto* scale = value.find("scale"s + axis);
        if (std::abs(double(off ? float(number(*off)) : 0.f) + (scale ? float(number(*scale)) : 1.f)) > FLT_MAX)
            error("Texture coordinate overflow");
    }
    result.components = program("m", value, lines);
    if (auto* variants = value.find("variants")) {
        if (as<Array>(*variants).empty()) error("Empty variants");
        for (auto& v : as<Array>(*variants)) {
            fields(v, {"component", "components", "shader", "state", "requires"});
            required(v, "shader");
            lines.push_back("{ std::remove_reference_t<decltype(m.variants[0])> v{};");
            program("v", v, lines);
            if (auto* list = v.find("requires")) {
                auto features = names(*list);
                if (std::ranges::contains(features, "vulkan"s) && std::ranges::contains(features, "opengl"s))
                    error("Conflicting backends");
                for (auto& f : features) {
                    static constexpr View supported[]{"vulkan",       "opengl",    "compute", "geometry",
                                                      "tessellation", "wireframe", "stencil"};
                    if (!std::ranges::contains(supported, f)) error("Invalid material feature");
                    lines.push_back("v.features.push_back(" + literal(f) + ");");
                }
            }
            lines.push_back("m.variants.push_back(v); }");
        }
    }
    if (auto* params = value.find("parameters")) {
        as<Object>(*params);
        for (auto& name : order)
            parameter(name, required(*params, name), lines);
    }
    return result;
}
}
