#include "Shader.hpp"
#include <Alpha/Json/Utf8.hpp>

namespace Shader {
namespace {
Status validate(Bytes& spirv, const Fields& fields, bool small) {
    Spirv ir;
    if (auto result = ir.inspect(spirv); !result) return result;
    std::map<std::string, Spirv::Pair> textures{{"albedo", {0, 0}}};
    Slots offsets;
    for (auto& f : fields) {
        if (f.kind == sampler) textures[f.name] = {small ? f.index + 1 : 1, small ? 0 : f.index + 1};
        else offsets[f.name] = (small ? base : 0) + f.index * 4;
    }
    if (ir.variables.size() != !offsets.empty()) return std::unexpected("Unexpected SPIR-V block count");
    for (auto [id, info] : ir.variables) {
        auto [storage, block] = info;
        if (ir.names[block] != "alphaParameters" || storage != (small ? 9 : 2))
            return std::unexpected("Unexpected SPIR-V parameter block");
        Slots actual;
        for (auto [key, value] : ir.offsets)
            if (key.first == block) actual[ir.members[key]] = value;
        if (actual != offsets) return std::unexpected("Unexpected SPIR-V offsets");
        if (!small && (ir.sets[id] != 1 || !ir.bindings.contains(id) || ir.bindings[id] != 0))
            return std::unexpected("Unexpected SPIR-V buffer binding");
        ir.bindings.erase(id);
    }
    for (auto [id, slot] : ir.bindings) {
        auto entry = textures.find(ir.names[id]);
        if (entry == textures.end() || !ir.sets.contains(id) || entry->second != Spirv::Pair{ir.sets[id], slot})
            return std::unexpected("Unexpected SPIR-V sampled image");
        textures.erase(entry);
    }
    if (!textures.empty()) return std::unexpected("Missing SPIR-V sampled image");
    return {};
}

Status vulkan(const Fields& fields, const std::string& body, bool small) {
    std::string source = R"(#version 450
layout(constant_id = 0) const bool alphaSrgb = false;
layout(set = 0, binding = 0) uniform sampler2D albedo;
layout(location = 0) flat in vec4 alphaTint;
layout(location = 1) in vec2 alphaUV;
layout(location = 2) in vec3 alphaNormal;
layout(location = 3) in vec3 alphaPosition;
layout(location = 0) out vec4 alphaOutput;
)";
    std::string members;
    for (auto& f : fields) {
        if (f.kind == sampler) {
            source += "layout(set = " + std::to_string(small ? 1 + f.index : 1) + ", binding = " +
                std::to_string(small ? 0 : 1 + f.index) + ") uniform sampler2D " + f.name + ";\n";
        } else {
            members += "layout(offset = " + std::to_string((small ? base : 0) + 4 * f.index) +
                ") " + std::string(kinds[f.kind]) + " " + f.name + ";\n";
        }
    }
    if (!members.empty()) {
        source += small ? "layout(push_constant, std430)" : "layout(set = 1, binding = 0, std140)";
        source += " uniform alphaParameters {\n" + members + "};\n";
    }
    source += "#line 1\n" + body + R"(
void main() {
    alphaOutput = shade(alphaUV, alphaTint);
    if (alphaSrgb) {
        vec3 rgb = alphaOutput.rgb;
        alphaOutput.rgb = mix(pow((rgb + 0.055) / 1.055, vec3(2.4)),
                              rgb / 12.92, lessThanEqual(rgb, vec3(0.04045)));
    }
}
)";
    return write("source.frag", source);
}
}

Status shade(const std::string& file, bool prepare) {
    auto original = read(file);
    if (original.size() > 1024 * 1024 || original.contains('\0')) return std::unexpected("Invalid shader source");
    for (std::size_t i = 0; i < original.size();) {
        if (static_cast<unsigned char>(original[i]) < 128) ++i;
        else if (!Alpha::Json::consumeUtf8(original, i)) return std::unexpected("Invalid shader UTF-8");
    }
    auto body = original;
    auto blank = [&](std::size_t i, std::size_t end) {
        for (; i < end; ++i) if (body[i] != '\n') body[i] = ' ';
    };
    constexpr auto letters = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789";
    std::vector<Text> words;
    for (std::size_t i = 0; (i = body.find_first_not_of(" \t\r\n", i)) != body.npos;) {
        if (body[i] == '#') return std::unexpected("Unexpected preprocessor directive");
        if (body.compare(i, 2, "//") == 0 || body.compare(i, 2, "/*") == 0) {
            bool block = body[i + 1] == '*';
            auto end = body.find(block ? "*/" : "\n", i + 2);
            if (block && end == body.npos) return std::unexpected("Unterminated comment");
            end = end == body.npos ? body.size() : end + 2 * block;
            blank(i, end);
            i = end;
            continue;
        }
        auto end = std::min(body.find_first_not_of(letters, i), body.size());
        if (end == i) ++end;
        words.emplace_back(body.data() + i, end - i);
        i = end;
    }
    Fields fields;
    Word cursor{}, images{};
    bool entry{};
    words.resize(words.size() + 14);
    for (std::size_t i = 0; i + 14 < words.size(); ++i) {
        auto t = words.data() + i;
        if (t[0] == "uniform") {
            if (!identifier(t[1]) || !identifier(t[2]) || t[3] != ";")
                return std::unexpected("Expected a separate uniform TYPE NAME; for each parameter");
            Word kind = std::ranges::find(kinds, t[1]) - kinds.begin();
            if (kind == kinds.size()) return std::unexpected("Unsupported shader uniform type");
            auto name = t[2];
            if (name.starts_with("alpha") || name.starts_with("gl_") || name == "albedo" ||
                name == "texture" || name == "texture2D" || name == "main" || name == "shade" ||
                std::ranges::find(fields, name, &Field::name) != fields.end())
                return std::unexpected("Reserved or duplicate shader uniform name");
            cursor = aligned(cursor, alignments[kind]);
            fields.push_back({std::string(name), kind, kind == sampler ? images++ : cursor});
            cursor += widths[kind];
            blank(t[0].data() - body.data(), t[3].data() - body.data() + 1);
            i += 3;
        } else if (t[0] == "main" && t[1] == "(") return std::unexpected("Renderer supplies main()");
        else if (t[0] == "texture2D") blank(t[0].data() - body.data() + 7, t[0].data() - body.data() + 9);
        else if (t[0] == "vec4" && t[1] == "shade" && t[2] == "(") {
            int j = 3;
            if (t[j] == "in") ++j;
            if (t[j++] != "vec2" || !identifier(t[j++]) || t[j++] != ",") continue;
            if (t[j] == "in") ++j;
            if (t[j] == "vec4" && identifier(t[j+1]) && t[j+2] == ")" && t[j+3] == "{") entry = true;
        }
    }
    if (!entry) return std::unexpected("Expected vec4 shade(vec2 uv, vec4 tint)");
    bool small = cursor * 4 <= pushBytes && images <= 3;
    if (prepare) return vulkan(fields, body, small);
    auto binary = read("stage.spv");
    if (!binary.empty()) if (auto result = validate(binary, fields, small); !result) return result;
    return packet(fields, original, binary, small ? 1 : 2);
}
}
