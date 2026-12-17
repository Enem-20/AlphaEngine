#include "Shader.hpp"
#include <Alpha/Json/Json.hpp>

namespace Shader {
namespace {
using namespace Alpha::Json;
struct Node {
    const Value* value{};
    Node(const Value& v) : value(&v) {}
    Node(const Value* v = nullptr) : value(v) {}
    Node operator[](Text name) const { return value ? value->find(name) : nullptr; }
    template<class T> const T& get() const {
        static const T empty{};
        if (value) if (auto* ptr = value->getIf<T>()) return *ptr;
        return empty;
    }
    const std::string& str() const { return get<std::string>(); }
    bool operator==(Text text) const { return str() == text; }
    const Array& items() const { return get<Array>(); }
    Node first() const { return items().empty() ? nullptr : &items().front(); }
    Word num(Word fallback = ~0u) const {
        if (value) if (auto* i = value->getIf<std::int64_t>(); i && *i >= 0 && *i < UINT32_MAX) return *i;
        return fallback;
    }
    bool flag() const { return get<bool>(); }
    bool float4() const { return (*this)["elementCount"].num() == 4 && (*this)["elementType"]["scalarType"] == "float32"; }
};

Result<Value> json(const std::string& file) {
    auto result = Codec{}.parse(read(file));
    if (!result) return std::unexpected(file + ": " + result.error());
    return result;
}

struct Material {
    Fields fields;
    Slots images{{"albedo", 0}};
    Word cursor{};
    std::optional<Word> push;

    Status add(Field field) {
        const auto& name = field.name;
        if (!identifier(name) || name.starts_with("alpha") || name.starts_with("gl_") ||
            name == "albedo" || std::ranges::find(fields, name, &Field::name) != fields.end())
            return std::unexpected("Reserved, invalid or duplicate material field: " + name);
        fields.push_back(std::move(field));
        return {};
    }

    Status uniform(Node p, Word parent) {
        const auto& name = p["name"].str();
        auto info = p["type"], binding = p["binding"];
        if (binding["kind"] != "uniform" || binding["offset"].num() > 0xffffff - parent)
            return std::unexpected("Unsupported binding for " + name);
        Word offset = parent + binding["offset"].num();
        if (info["kind"] == "struct") {
            for (Node member : info["fields"].items())
                if (auto r = uniform(member, offset); !r) return r;
            return {};
        }
        Field f{name, sampler, offset / 4};
        if (info["kind"] == "array") {
            f.count = info["elementCount"].num();
            f.stride = binding["elementStride"].num() / 4;
            if (!f.count || f.count > 0xfffff || !f.stride) return std::unexpected("Expected fixed array: " + name);
            info = info["elementType"];
        }
        if (info["scalarType"] == "float32") f.kind = 0;
        else if (info["scalarType"] == "int32") f.kind = 1;
        else if (info["scalarType"] == "bool") f.kind = 2;
        else if (info["elementType"]["scalarType"] == "float32") {
            Word width = 0;
            if (info["kind"] == "vector") width = info["elementCount"].num();
            if (info["kind"] == "matrix" && info["rowCount"].num() == info["columnCount"].num())
                width = f.rows = info["rowCount"].num();
            if (width >= 2 && width <= 4) f.kind = width + 1;
        }
        if (f.kind == sampler || offset % 4 || (f.stride && f.stride != 4 * f.rows))
            return std::unexpected("Unsupported Slang uniform " + name);
        Word words = f.stride ? f.count * f.stride : f.rows > 1 ? 4 * f.rows : widths[f.kind];
        Word align = f.stride || f.rows > 1 ? 4 : alignments[f.kind];
        if (binding["size"].num() != 4 * words || (f.index != aligned(cursor, align) && f.index != aligned(cursor, 4)))
            return std::unexpected("Unexpected uniform layout for " + name);
        cursor = f.index + words;
        return add(std::move(f));
    }

    Status parse(Node reflection) {
        Node block;
        for (Node p : reflection["parameters"].items()) {
            auto info = p["type"];
            const auto& name = p["name"].str();
            if (name == "albedo" || name == "alphaSrgb") continue;
            if (p["binding"]["kind"] == "pushConstantBuffer") {
                if (block.value || info["kind"] != "constantBuffer" || info["elementType"]["kind"] != "struct")
                    return std::unexpected("Expected one fragment push constant block");
                block = info["elementVarLayout"];
            } else if (info["kind"] == "resource") {
                if (info["baseShape"] != "texture2D" || !info["combined"].flag() || !info["resultType"].float4())
                    return std::unexpected("Expected Sampler2D for " + name);
                auto index = Word(images.size());
                if (auto r = add({name, sampler, index - 1}); !r) return r;
                images.emplace(name, index);
            } else if (auto r = uniform(p, 0); !r) return r;
        }
        if (!block.value) return {};
        auto size = block["binding"]["size"].num();
        if (!size || size > pushBytes) return std::unexpected("Fragment push constants must fit in 48 bytes");
        push = cursor = aligned(cursor, 4);
        for (Node member : block["type"]["fields"].items())
            if (auto r = uniform(member, *push * 4); !r) return r;
        if (cursor <= *push || (cursor - *push) * 4 > size) return std::unexpected("Invalid fragment push constant layout");
        return {};
    }

    bool layout(Node types, Node block, int start, unsigned depth = 0) const {
        if (depth > maxDepth || !types[block.str()].value) return false;
        for (Node f : types[block.str()]["members"].items()) {
            if (f["offset"].num() > 0xffffff) return false;
            int offset = start + int(f["offset"].num());
            auto it = std::ranges::find(fields, f["name"].str(), &Field::name);
            auto type = f["type"];
            if (types[type.str()].value) {
                auto nested = types[type.str()]["members"];
                if (it != fields.end() && it->stride && nested.items().size() == 1 && nested.first()["array"].value) {
                    f = nested.first();
                    if (f["offset"].num() > 0xffffff) return false;
                    offset += int(f["offset"].num());
                } else {
                    if (!layout(types, type, offset, depth + 1)) return false;
                    continue;
                }
            }
            if (it == fields.end() || offset != int(it->index * 4)) return false;
            if (it->rows > 1) {
                if (f["type"] != "mat" + std::to_string(it->rows) || f["matrix_stride"].num() != 16 || f["row_major"].flag()) return false;
            } else if (f["type"] != (it->kind == 2 ? "int"sv : kinds[it->kind])) return false;
            if (it->stride && (f["array"].items().size() != 1 || f["array"].first().num() != it->count ||
                               f["array_stride"].num() != 4 * it->stride)) return false;
        }
        return true;
    }

    Status verify(Node data, Text stage) const {
        auto blocks = data["push_constants"];
        bool hasPush = stage == "frag" && push.has_value();
        if (stage == "vert") {
            for (Node block : blocks.items())
                if (block["name"] != "alphaMesh") return std::unexpected("Unexpected vertex push constants");
        } else if (blocks.items().size() != hasPush) return std::unexpected("Unexpected push constants");
        if (!data["images"].items().empty() || !data["ssbos"].items().empty()) return std::unexpected("Unexpected storage resource");
        if (stage != "vert" && stage != "frag") {
            constexpr std::array expected{"vec4"sv, "vec2"sv, "vec3"sv, "vec3"sv};
            for (auto io : {"inputs"sv, "outputs"sv}) for (Node item : data[io].items()) {
                auto slot = item["location"].num();
                if (slot >= expected.size() || item["type"] != expected[slot]) return std::unexpected("Expected AlphaVertex");
                if (io == "inputs" && stage != "tese" && (item["array"].items().size() != 1 || item["array"].first().num() != 3))
                    return std::unexpected("Expected a triangle of three vertices");
            }
        }
        for (Node tex : data["textures"].items()) {
            auto slot = images.find(tex["name"].str());
            if (tex["type"] != "sampler2D" || slot == images.end() || tex["set"].num() != (slot->second != 0) ||
                tex["binding"].num() != slot->second) return std::unexpected("Unexpected image binding");
        }
        for (Node block : data["ubos"].items())
            if (block["set"].num() != 1 || block["binding"].num() != 0 || !layout(data["types"], block["type"], 0))
                return std::unexpected("Unexpected material layout");
        if (hasPush && !layout(data["types"], blocks.first()["type"], int(*push * 4) - int(base)))
            return std::unexpected("Unexpected push constant layout");
        return {};
    }
};

Status compute(Node reflection, Bytes& code, Node cross) {
    std::array<std::vector<std::string>, 2> groups;
    std::set<std::string> buffers;
    bool push{};
    for (Node p : reflection["parameters"].items()) {
        auto info = p["type"];
        if (p["binding"]["kind"] == "pushConstantBuffer") {
            if (push || info["elementType"]["kind"] != "vector" || !info["elementType"].float4())
                return std::unexpected("Compute push constants must be one float4");
            push = true;
            continue;
        }
        const auto& name = p["name"].str();
        if (!identifier(name) || !info["resultType"].float4()) return std::unexpected("Unsupported compute resource " + name);
        bool output = info["access"] == "readWrite";
        if (info["baseShape"] == "structuredBuffer") {
            if (!output && info["access"].value && info["access"] != "read") return std::unexpected("Invalid buffer access");
            buffers.insert(name);
        } else if (info["baseShape"] != "texture2D" || !(output ? p["format"] == "rgba8" : info["combined"].flag()))
            return std::unexpected("Expected Sampler2D or rgba8 image");
        groups[output].push_back(name);
    }
    if (groups[1].empty()) return std::unexpected("Compute pass requires at least one writable output");
    Slots slots;
    std::vector<std::string> names;
    for (auto& group : groups) for (auto& name : group) {
        slots.emplace(name, names.size());
        names.push_back(name);
    }
    if (!cross.value) return Spirv{}.inspect(code, slots, true);
    for (auto key : {"textures", "images"}) for (Node tex : cross[key].items()) {
        auto it = slots.find(tex["name"].str());
        if (it == slots.end() || tex["set"].num() || tex["binding"].num() != it->second ||
            (it->second < groups[0].size() ? tex["type"] != "sampler2D" : tex["type"] != "image2D" || tex["format"] != "rgba8"))
            return std::unexpected("Invalid compute image");
    }
    for (Node block : cross["ssbos"].items()) {
        auto slot = block["binding"].num();
        auto fields = cross["types"][block["type"].str()]["members"];
        auto field = fields.first();
        if (block["set"].num() || slot >= names.size() || !buffers.contains(names[slot]) ||
            block["readonly"].flag() != (slot < groups[0].size()) || fields.items().size() != 1 ||
            field["type"] != "vec4" || field["array_stride"].num() != 16 || field["offset"].num())
            return std::unexpected("Invalid structured buffer");
    }
    Node entry = cross["entryPoints"].first();
    for (Node flag : entry["workgroup_size_is_spec_constant_id"].items())
        if (flag.flag()) return std::unexpected("Expected constant workgroup");
    auto& size = entry["workgroup_size"].items();
    if (size.size() != 3 || Node(size[2]).num() != 1) return std::unexpected("Expected two-dimensional workgroup");
    Bytes payload;
    put(payload, 2);
    for (Node dim : size) {
        if (!dim.num(0)) return std::unexpected("Invalid workgroup size");
        put(payload, dim.num());
    }
    for (auto& group : groups) {
        put(payload, group.size());
        for (auto& name : group) {
            put(payload, buffers.contains(name));
            blob(payload, name);
        }
    }
    return packet({}, payload, code, 4);
}

using Attributes = std::vector<std::pair<std::string, Word>>;
Result<Attributes> attributes(Node data, Word start) {
    Attributes result;
    for (Node p : data["entryPoints"].first()["parameters"].items()) {
        if (p["name"] != "extra") continue;
        for (Node f : p["type"]["fields"].items()) {
            auto info = f["type"];
            auto width = info["elementCount"].num(1);
            auto element = info["kind"] == "vector" ? info["elementType"] : info;
            if ((info["kind"] != "scalar" && info["kind"] != "vector") || element["scalarType"] != "float32" ||
                !width || width > 4 || p["binding"]["index"].num() != start || f["binding"]["index"].num() != result.size() ||
                !identifier(f["name"].str())) return std::unexpected("Expected float vertex attribute");
            result.emplace_back(f["name"].str(), width);
        }
    }
    return result;
}

Status profiles(Bytes& out, Text stage) {
    for (auto version : {"120", "130", "150", "330"}) {
        auto glsl = read(std::string(stage) + version);
        if (glsl.empty()) return std::unexpected("Missing GLSL profile");
        blob(out, glsl);
    }
    return {};
}
}

Status slang(const std::string& stage, bool prepare) {
    const bool isCompute = stage == "comp";
    auto reflection = json(isCompute ? "comp.json" : "frag.json");
    if (!reflection) return std::unexpected(reflection.error());
    Material material;
    if (!isCompute) if (auto r = material.parse(*reflection); !r) return r;
    if (prepare) {
        auto code = read(stage + ".spv");
        auto r = isCompute ? compute(*reflection, code, {}) :
            Spirv{}.inspect(code, material.images, false, stage == "frag" && material.push.has_value());
        if (!r) return r;
        if (stage == "vert" || stage == "glvert") {
            auto input = json(stage + ".json");
            if (!input) return std::unexpected(input.error());
            auto attrs = attributes(*input, stage == "vert" ? 3 : 9);
            if (!attrs) return std::unexpected(attrs.error());
            if (auto count = write("count", std::to_string(attrs->size())); !count) return count;
        }
        return write(stage + ".spv", code);
    }
    Bytes payload, fragment;
    std::array<Bytes, 4> stages;
    Attributes extras;
    bool extended = material.push.has_value() || std::ranges::any_of(material.fields, [](auto& f) { return f.stride || f.rows > 1; });
    constexpr std::array graphics{"vert"sv, "geom"sv, "tesc"sv, "tese"sv};
    for (std::string key : {"comp", "frag", "vert", "glvert", "geom", "tesc", "tese"}) {
        auto code = read(key + ".spv");
        if (code.empty()) continue;
        auto data = json(key + ".cross");
        if (!data) return std::unexpected(data.error());
        Node cross(*data);
        auto entries = cross["entryPoints"];
        auto mode = key == "glvert" ? "vert" : key;
        if (entries.items().size() != 1 || entries.first()["name"] != "main" || entries.first()["mode"] != mode)
            return std::unexpected("Expected a single entry point main for " + mode);
        if (isCompute) return compute(*reflection, code, cross);
        if (auto r = material.verify(cross, mode); !r) return r;
        if (key == "frag") fragment = std::move(code);
        else if (key != "glvert") {
            auto it = std::ranges::find(graphics, key);
            if (it == graphics.end()) return std::unexpected("Invalid graphics stage");
            stages[it - graphics.begin()] = std::move(code);
            extended = true;
        }
        if (mode == "vert") {
            auto input = json(key + ".json");
            if (!input) return std::unexpected(input.error());
            auto attrs = attributes(*input, key == "vert" ? 3 : 9);
            if (!attrs) return std::unexpected(attrs.error());
            if (key == "glvert" && extras != *attrs) return std::unexpected("Inconsistent vertex attributes");
            extras = std::move(*attrs);
        }
    }
    if (fragment.empty()) return std::unexpected("Missing fragment stage");
    if (material.push) put(payload, *material.push);
    if (extended) {
        put(payload, 1);
        put(payload, extras.size());
        for (auto& [name, width] : extras) {
            put(payload, width);
            blob(payload, name);
        }
        for (auto& code : stages) blob(payload, code);
        if (!stages[0].empty()) if (auto r = profiles(payload, "glvert"); !r) return r;
    }
    if (auto r = profiles(payload, "frag"); !r) return r;
    return packet(material.fields, payload, fragment, material.push ? 5 : extended ? 4 : 3);
}
}
