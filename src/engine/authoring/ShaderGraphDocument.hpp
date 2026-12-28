#pragma once
#include <Alpha/Engine/Authoring/ShaderCompiler.hpp>
namespace Alpha::Engine::Authoring::Shaders {
struct Document {
    static constexpr Text extension = ".shadergraph.json";
    using Files = ShaderCompiler::Files;
    std::string name, original;
    Files hashes;
    Graph graph;
    static bool validName(Text name) { return Graph::validName(name); }
    static std::string file(const std::string& key) { return "shaders/" + key + std::string(extension); }
    static Result<std::string> encode(const Graph& graph, const Files& hashes) {
        if (auto valid = graph.validate(); !valid) return fail(valid.error());
        if (!Alpha::Engine::MaterialRules::relativePath(graph.texture))
            return fail("Use a relative texture path under assets");
        Object maps;
        for (unsigned i = 0; i < Graph::MapCount; ++i) {
            if (!Alpha::Engine::MaterialRules::relativePath(graph.maps[i])) return fail("Invalid material map path");
            if (!graph.maps[i].empty()) maps[std::string(Graph::samplers[i])] = graph.maps[i];
        }
        Array list;
        for (const auto& n : graph.nodes) {
            Object node{{"id", n.id},
                                     {"op", spec(n.op).name},
                                     {"x", n.x},
                                     {"y", n.y},
                                     {"inputs", Array{n.inputs[0], n.inputs[1]}},
                        {"values", values(n.values)}};
            if (!n.label.empty()) node["label"]=n.label;
            if (n.op==Op::Custom) node["expression"]=n.expression;
            if (n.op==Op::Subgraph) node["reference"]=n.reference;
            list.emplace_back(std::move(node));
        }
        Object generated;
        for (const auto& [key, hash] : hashes) generated[key] = hash;
        return Codec{}.serialize(Object{{"version", 1},
                                        {"nodes", std::move(list)},
                                        {"texture", graph.texture},
                                        {"maps", std::move(maps)},
                                        {"hdr", graph.hdr},
                                        {"generated", std::move(generated)},
                                        {"origin", values(graph.origin)},
                                        {"scale", values(graph.scale)},
                                        {"eye", values(graph.eye)}});
    }
    static int integer(const Value* v) {
        auto p = v ? v->getIf<std::int64_t>() : nullptr;
        return p && *p >= -32768 && *p <= 32768 ? int(*p) : -99999;
    }
    static bool vector(const Value* raw, Vector& out) {
        auto* data = raw ? raw->getIf<Array>() : nullptr;
        if (!data || data->size() != 4) return false;
        for (int i = 0; i < 4; ++i) {
            if (auto p = (*data)[i].getIf<double>(); p && std::abs(*p) <= 10000)
                out[i] = float(*p);
            else if (auto n = integer(&(*data)[i]); n != -99999)
                out[i] = float(n);
            else
                return false;
        }
        return true;
    }
    static Result<Document> decode(std::string data) {
        auto json = Codec{}.parse(data);
        if (!json || integer(json->find("version")) != 1) return fail("Unknown Shader Graph format");
        auto* nodes = json->find("nodes");
        auto* list = nodes ? nodes->getIf<Array>() : nullptr;
        if (!list || list->size() > Graph::limit) return fail("Invalid graph size");
        Document doc;
        auto& g = doc.graph;
        if (auto texture = json->find("texture")) {
            auto name = texture->getIf<std::string>();
            if (!name || !Alpha::Engine::MaterialRules::relativePath(*name)) return fail("Invalid albedo asset path");
            g.texture = *name;
        }
        if (auto hdr = json->find("hdr")) {
            auto enabled = hdr->getIf<bool>();
            if (!enabled) return fail("Invalid HDR setting");
            g.hdr = *enabled;
        }
        if (auto maps = json->find("maps")) {
            if (!maps->getIf<Object>()) return fail("Expected a set of PBR maps");
            for (unsigned i = 0; i < Graph::MapCount; ++i)
                if (auto value = maps->find(Graph::samplers[i])) {
                    auto path = value->getIf<std::string>();
                    if (!path || !Alpha::Engine::MaterialRules::relativePath(*path)) return fail("Invalid material map path");
                    g.maps[i] = *path;
                }
        }
        if (!vector(json->find("origin"), g.origin) || !vector(json->find("scale"), g.scale) ||
            !vector(json->find("eye"), g.eye))
            return fail("Missing graph transforms");
        for (auto& item : *list) {
            auto* type = item.find("op");
            auto* ports = item.find("inputs");
            if (!type || !ports) return fail("Missing graph node properties");
            auto* inputs = ports->getIf<Array>();
            auto* key = type->getIf<std::string>();
            if (!key || !inputs || inputs->size() != 2) return fail("Invalid graph node");
            auto it = std::ranges::find(ops, *key, &Spec::name);
            if (it == std::end(ops)) return fail("Unknown node type");
            Node node{integer(item.find("id")), Op(it - ops), integer(item.find("x")), integer(item.find("y"))};
            auto read=[&](Text field,std::string& out){
                if (auto* raw=item.find(field)) {
                    auto* value=raw->getIf<std::string>();
                    if (!value) return false;
                    out=*value;
                }
                return true;
            };
            if (!read("label",node.label) || !read("reference",node.reference) ||
                !read("expression",node.expression)) return fail("Expected node text");
            node.inputs = {integer(&inputs->front()), integer(&inputs->back())};
            if (node.x == -99999 || node.y == -99999 || !vector(item.find("values"), node.values))
                return fail("Invalid node coordinates or parameters");
            g.nodes.push_back(node);
        }
        if (auto status = g.validate(); !status) return fail(status.error());
        if (auto hashes = json->find("generated"); hashes && hashes->getIf<Object>())
            for (const auto& [key, hash] : *hashes->getIf<Object>())
                if (auto value = hash.getIf<std::string>(); value && value->size() == 16) doc.hashes[key] = *value;
        doc.original = std::move(data);
        return doc;
    }
};
}
