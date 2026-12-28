#pragma once
#include "AssetFingerprint.hpp"
#include "PlayApi.hpp"
#include "ProjectChanges.hpp"
#include <Alpha/Json/Json.hpp>
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <map>

namespace Editor::Behavior {
using Alpha::Engine::fail;
using Alpha::Engine::Result;
using Alpha::Engine::Status;
enum Op { Read, Constant, Seconds, Add, Multiply, Greater, Choose, Write, Count };
struct Spec {
    const char* title;
    int pins;
};
inline constexpr Spec ops[]{{"Read", 0},     {"Constant", 0}, {"Delta time", 0}, {"Add", 2},
                            {"Multiply", 2}, {"Greater", 2},  {"Select", 3},     {"Write", 1}};
inline constexpr const char* phases[]{"Input", "Simulation", "Physics", "Animation", "Camera", "Rendering"};

struct Node {
    Op op{};
    int x{}, y{};
    std::array<int, 3> inputs{-1, -1, -1};
    std::string field;
    float number{1};
    bool operator==(const Node&) const = default;
};

struct Graph {
    static constexpr int limit = 64;
    int phase{1};
    std::vector<Node> nodes;
    bool operator==(const Graph&) const = default;
    void erase(int i) {
        nodes.erase(nodes.begin() + i);
        for (auto& n : nodes)
            for (auto& link : n.inputs)
                if (link == i)
                    link = -1;
                else if (link > i)
                    --link;
    }
    Result<std::vector<int>> order() const {
        if (nodes.empty() || nodes.size() > limit || phase < 0 || phase >= int(std::size(phases)))
            return fail("Choose a phase and add up to 64 nodes");
        std::array<int, limit> marks{};
        std::vector<int> sorted;
        auto visit = [&](auto& self, int i) -> Status {
            if (i < 0 || i >= int(nodes.size())) return fail("Connect all inputs");
            if (marks[i] == 1) return fail("A wire forms a cycle");
            if (marks[i] == 2) return {};
            marks[i] = 1;
            const auto& n = nodes[i];
            if (n.op < 0 || n.op >= Count || !std::isfinite(n.number)) return fail("Invalid node");
            for (int pin = 0; pin < ops[n.op].pins; ++pin) {
                int link = n.inputs[pin];
                if (auto s = self(self, link); !s) return s;
                if (nodes[link].op == Write) return fail("A Write node has no output");
            }
            sorted.push_back(i);
            marks[i] = 2;
            return {};
        };
        for (int i = 0; i < int(nodes.size()); ++i)
            if (nodes[i].op == Write)
                if (auto s = visit(visit, i); !s) return fail(s.error());
        if (sorted.empty()) return fail("Add a Write node");
        if (sorted.size() != nodes.size()) return fail("Connect or delete unused nodes");
        return sorted;
    }
    Result<std::string> encode() const {
        Alpha::Json::Array items;
        for (const auto& n : nodes) {
            Alpha::Json::Array inputs;
            for (int pin : n.inputs)
                inputs.emplace_back(pin);
            items.emplace_back(Alpha::Json::Object{{"op", ops[n.op].title},
                                                   {"x", n.x},
                                                   {"y", n.y},
                                                   {"field", n.field},
                                                   {"number", n.number},
                                                   {"inputs", std::move(inputs)}});
        }
        return Alpha::Json::Codec{}.serialize(Alpha::Json::Object{{"phase", phase}, {"nodes", std::move(items)}});
    }
    static Result<Graph> parse(std::string_view source) {
        using namespace Alpha::Json;
        auto doc = Codec{}.parse(source);
        if (!doc) return fail(doc.error());
        auto integer = [](const Value* v) {
            auto* n = v ? v->getIf<std::int64_t>() : nullptr;
            return n && *n >= -10000 && *n <= 10000 ? int(*n) : -10001;
        };
        Graph g;
        g.phase = integer(doc->find("phase"));
        auto* raw = doc->find("nodes");
        auto* list = raw ? raw->getIf<Array>() : nullptr;
        if (!list || list->size() > limit || g.phase < 0 || g.phase >= int(std::size(phases)))
            return fail("Invalid graph");
        for (const auto& item : *list) {
            auto& n = g.nodes.emplace_back();
            n.x = integer(item.find("x"));
            n.y = integer(item.find("y"));
            auto text = [&](const char* key) {
                auto* v = item.find(key);
                return v ? v->getIf<std::string>() : nullptr;
            };
            auto* name = text("op");
            auto* field = text("field");
            auto* links = item.find("inputs");
            auto* pins = links ? links->getIf<Array>() : nullptr;
            auto* value = item.find("number");
            if (!name || !field || !pins || pins->size() != 3 || !value || n.x < -10000 || n.y < -10000)
                return fail("Invalid graph node");
            auto op = std::ranges::find_if(ops, [&](Spec s) { return *name == s.title; });
            if (op == std::end(ops)) return fail("Unknown ECS node");
            n.op = Op(op - ops);
            n.field = *field;
            if (auto* f = value->getIf<double>())
                n.number = float(*f);
            else if (auto* i = value->getIf<std::int64_t>())
                n.number = float(*i);
            else
                return fail("Invalid constant");
            if (!std::isfinite(n.number)) return fail("Expected a finite constant");
            for (int i = 0; i < 3; ++i) {
                int pin = integer(&(*pins)[i]);
                if (pin < -1 || pin >= int(list->size())) return fail("Invalid wire");
                n.inputs[i] = pin;
            }
        }
        return g;
    }
};

inline bool identifier(std::string_view s) {
    return !s.empty() && s.front() != '_' && !(s.front() >= '0' && s.front() <= '9') &&
           s.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVW"
                               "XYZ0123456789_") == s.npos;
}
struct Binding {
    std::string type, field, header;
    bool integral{};
};
using Bindings = std::map<std::string, Binding>;
inline Bindings reflect(std::span<const ComponentSource> sources) {
    Bindings fields;
    for (const auto& src : sources) {
        if (!src.path.starts_with("src/") || !src.path.ends_with(".hpp") || src.path.contains("..") ||
            src.path.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQ"
                                       "RSTUVWXYZ0123456789_./-") != std::string::npos ||
            !identifier(src.value.type))
            continue;
        for (const auto& number : src.numbers) {
            if (!identifier(number.field) ||
                std::ranges::find(src.choices, number.field, &ComponentChoice::field) != src.choices.end())
                continue;
            // Levels::assign takes a double. Exclude integer ranges it cannot
            // represent exactly.
            if (number.integral && (number.minimum < -9007199254740991. || number.maximum > 9007199254740991.))
                continue;
            fields.emplace(src.value.type + "." + number.field,
                           Binding{src.value.type, number.field, src.path.substr(4), number.integral});
        }
    }
    return fields;
}

struct Compiler {
    static Result<std::string> generate(const Graph& graph, const Bindings& fields, std::string name) {
        if (!identifier(name)) return fail("Use a C++ identifier for the graph filename");
        auto order = graph.order();
        if (!order) return fail(order.error());
        std::map<std::string, std::string> types;
        std::map<std::string, int> writes;
        for (auto& n : graph.nodes)
            if (n.op == Read || n.op == Write) {
                auto key = fields.find(n.field);
                if (key == fields.end()) return fail("Select an available numeric field for " + n.field);
                if (n.op == Write && !writes.emplace(n.field, 1).second) return fail("Only one Write per field");
                types.emplace(key->second.type, key->second.header);
            }
        std::string out = "#pragma once\n#include <Scenes.hpp>\n#include "
                          "<Alpha/Engine/SceneApplication.hpp>\n";
        std::string args;
        for (auto& [type, header] : types) {
            out += "#include \"" + header + "\"\n";
            args += ", Components::" + type;
        }
        out += "\nnamespace Gameplay {\nstruct " + name +
               "System {\n"
               "    static constexpr auto phase = Alpha::Engine::Game::Phase::" +
               phases[graph.phase] +
               ";\n"
               "    Scenes::Selection<Alpha::Engine::ComponentMatch::All" +
               args +
               "> selection;\n"
               "    Alpha::Engine::Status update(Alpha::Engine::Runtime& runtime, "
               "Scenes& scenes, float dt) {\n"
               "        return selection.each(scenes, runtime, [&](unsigned, "
               "Alpha::Engine::GameObject& object) -> Alpha::Engine::Status {\n";
        for (auto& [type, header] : types)
            out += "            auto& c_" + type + " = *object.getComponent<Components::" + type + ">();\n";
        auto value = [](int i) { return "v" + std::to_string(i); };
        std::string assignments;
        for (int index : *order) {
            const auto& n = graph.nodes[index];
            auto a = value(n.inputs[0]), b = value(n.inputs[1]), c = value(n.inputs[2]);
            std::string expr;
            switch (n.op) {
            case Read:
                expr = fields.at(n.field).integral ? "double(c_" + n.field + ")" : "c_" + n.field;
                break;
            case Constant: {
                char text[48];
                auto end = std::to_chars(text, text + sizeof text, n.number, std::chars_format::scientific);
                expr = std::string(text, end.ptr) + "f";
                break;
            }
            case Seconds:
                expr = "dt";
                break;
            case Add:
                expr = a + " + " + b;
                break;
            case Multiply:
                expr = a + " * " + b;
                break;
            case Greater:
                expr = a + " > " + b;
                break;
            case Choose:
                expr = a + " ? " + b + " : " + c;
                break;
            case Write:
                out += "            auto " + value(index) + " = c_" + n.field +
                       ";\n"
                       "            if (!Alpha::Engine::Levels::assign(" +
                       value(index) + ", " + a +
                       "))\n"
                       "                return Alpha::Engine::fail(\"Invalid graph "
                       "value for " +
                       n.field + "\");\n";
                assignments += "            c_" + n.field + " = " + value(index) + ";\n";
                continue;
            default:
                return fail("Invalid operation");
            }
            out += "            const auto " + value(index) + " = " + expr + ";\n";
        }
        out += assignments + "            return {};\n        });\n    }\n};\n}\n";
        return "// Generated ECS graph " + name + " " + AssetFingerprint::hash(out) + "\n" + out;
    }
    static Result<ProjectChange> stage(const std::filesystem::path& path, const Graph& graph, const Bindings& fields) {
        std::string name = path.stem().string();
        if (!name.ends_with(".ecs") || path.extension() != ".json") return fail("Expected a .ecs.json asset");
        name.resize(name.size() - 4);
        auto bytes = generate(graph, fields, name);
        if (!bytes) return fail(bytes.error());
        ProjectChange result;
        result.path = path.parent_path() / (name + "System.hpp");
        result.after = std::move(*bytes);
        std::error_code ec;
        if (!std::filesystem::exists(result.path, ec) && !ec)
            result.kind = ProjectChange::Kind::Create;
        else {
            if (ec || std::filesystem::is_symlink(result.path, ec) || ec ||
                std::filesystem::file_size(result.path, ec) > 1024 * 1024 || ec)
                return fail("Unsafe system path");
            auto old = Alpha::Engine::readDocumentFile(result.path);
            if (!old) return fail(old.error());
            auto newline = old->find('\n');
            if (newline == std::string::npos ||
                old->substr(0, newline) != "// Generated ECS graph " + name + " " +
                                               AssetFingerprint::hash(std::string_view(*old).substr(newline + 1)))
                return fail("System header was edited outside the graph. Back it up "
                            "before replacing it.");
            result.before = std::move(*old);
        }
        return result;
    }
};
} // namespace Editor::Behavior
