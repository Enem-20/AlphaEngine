#pragma once
#include "AssetFingerprint.hpp"
#include "PlayApi.hpp"
#include <Alpha/Json/Json.hpp>
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <map>
#include <span>

namespace Editor::Behavior {
using Alpha::Engine::fail;
using Alpha::Engine::Result;
using Alpha::Engine::Status;
enum Op {
    Read,
    Constant,
    Seconds,
    Add,
    Multiply,
    Greater,
    Choose,
    Write,
    OnStart,
    Every,
    Argument,
    Function,
    Call,
    Repeat,
    Equal,
    Not,
    Index,
    SceneSize,
    OtherRead,
    OtherWrite,
    HasField,
    Subtract,
    Less,
    Variable,
    Store,
    Native,
    Script,
    Subgraph,
    ReturnValue,
    Boolean,
    Integer,
    Velocity2D,
    Velocity3D,
    Sound,
    Animate,
    Visible,
    Progress,
    Count
};
enum class Kind { Number, Integer, Boolean, Function, None };
inline constexpr const char* kinds[]{"float", "int", "bool", "function", "action"};
inline constexpr const char* typeName(Kind k) { return kinds[int(k)]; }
struct Spec {
    const char* title;
    int pins;
    const char* labels[3]{"A", "B", "C"};
};
inline constexpr Spec ops[]{{"Read", 0},
                            {"Constant", 0},
                            {"Delta time", 0},
                            {"Add", 2},
                            {"Multiply", 2},
                            {"Greater", 2},
                            {"Select", 3, {"Condition", "True", "False"}},
                            {"Write", 2, {"Value", "When (optional)"}},
                            {"On start", 0},
                            {"Every N", 0},
                            {"Argument", 0},
                            {"Function", 1, {"Result"}},
                            {"Call", 2, {"Function", "Argument"}},
                            {"Repeat", 2, {"Function", "Initial value"}},
                            {"Equal", 2},
                            {"Not", 1},
                            {"Index", 0},
                            {"Size", 0},
                            {"Read at", 1, {"Index"}},
                            {"Write at", 3, {"Value", "Index", "When (optional)"}},
                            {"Has at", 1, {"Index"}},
                            {"Subtract", 2},
                            {"Less", 2},
                            {"Get var", 0},
                            {"Set var", 2, {"Value", "When (optional)"}},
                            {"C++", 3},
                            {"Lua", 3},
                            {"Subgraph", 1, {"Value"}},
                            {"Return", 1, {"Result"}},
                            {"Boolean", 0},
                            {"Integer", 0},
                            {"Move 2D", 3, {"Velocity X", "Velocity Y", "When (optional)"}},
                            {"Move 3D", 3, {"Velocity X", "Velocity Y", "Velocity Z"}},
                            {"Sound", 2, {"Volume 0..2", "When (optional)"}},
                            {"Animate", 3, {"Clip index", "Speed", "When (optional)"}},
                            {"Show UI", 2, {"Visible", "When (optional)"}},
                            {"UI bar", 2, {"Value 0..1", "When (optional)"}}};
static_assert(std::size(ops) == Count);
inline constexpr bool action(Op op) { return op >= Velocity2D && op <= Progress; }
inline constexpr bool writes(Op op) {
    return op == Write || op == OtherWrite || op == Store || op == ReturnValue || action(op);
}
inline constexpr bool external(Op op) { return op == Native || op == Script || op == Subgraph; }
inline constexpr bool variable(Op op) { return op == Variable || op == Store; }
inline constexpr bool peer(Op op) { return op == OtherRead || op == OtherWrite || op == HasField; }
inline constexpr bool usesField(Op op) { return peer(op) || op == Read || op == Write; }
inline constexpr bool reusable(Op op) {
    return !usesField(op) && !variable(op) && !action(op) && op != Script && op != OnStart && op != Every &&
           op != Seconds && op != Index && op != SceneSize && op != Call && op != Repeat && op != Function;
}
inline constexpr bool counted(Op op) { return op == Repeat || op == Every; }
inline constexpr int countLimit(Op op) { return op == Repeat ? 128 : 65535; }
inline constexpr bool functionPin(Op op, int pin) { return (op == Call || op == Repeat) && pin == 0; }
inline constexpr bool optionalPin(Op op, int pin) {
    return op == Native || op == Script ||
           (writes(op) && op != ReturnValue && op != Velocity3D && pin == ops[op].pins - 1);
}
inline constexpr const char* phases[]{"Input", "Simulation", "Physics", "Animation", "Camera", "Rendering"};

struct Node {
    Op op{};
    int x{}, y{};
    std::array<int, 3> inputs{-1, -1, -1};
    std::string field;
    float number{1};
    Kind kind{Kind::Number};
    bool operator==(const Node&) const = default;
};

struct Graph {
    static constexpr int limit = Alpha::Engine::BehaviorTrace::nodeLimit;
    int phase{1};
    std::vector<Node> nodes;
    bool operator==(const Graph&) const = default;
    bool library() const { return std::ranges::find(nodes, ReturnValue, &Node::op) != nodes.end(); }
    // A draft may have unconnected pins or unused nodes. Only the proposed
    // dependency needs to be acyclic here, not a complete compilable graph.
    bool dependsOn(int node, int ancestor) const {
        std::array<bool, limit> seen{};
        auto visit = [&](auto& self, int i) -> bool {
            if (i < 0 || seen[i]) return false;
            if (i == ancestor) return true;
            seen[i] = true;
            for (const int input : nodes[i].inputs)
                if (self(self, input)) return true;
            return false;
        };
        return visit(visit, node);
    }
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
            return fail("Choose a phase and add up to " + std::to_string(limit) + " nodes");
        std::array<int, limit> marks{};
        std::vector<int> sorted;
        auto visit = [&](auto& self, int i) -> Status {
            if (i < 0 || i >= int(nodes.size())) return fail("Connect all inputs");
            if (marks[i] == 1) return fail("A wire forms a cycle");
            if (marks[i] == 2) return {};
            marks[i] = 1;
            const auto& n = nodes[i];
            if (n.op < 0 || n.op >= Count || !std::isfinite(n.number)) return fail("Invalid node");
            if (counted(n.op) && (n.number < 1 || n.number > countLimit(n.op) || std::trunc(n.number) != n.number))
                return fail("Expected a positive whole event interval or iteration count");
            for (int pin = 0; pin < ops[n.op].pins; ++pin) {
                int link = n.inputs[pin];
                if (optionalPin(n.op, pin) && link == -1) continue;
                if (auto s = self(self, link); !s) return s;
                if (writes(nodes[link].op)) return fail("A Write node has no output");
                if (functionPin(n.op, pin) != (nodes[link].op == Function))
                    return fail("Connect Function to the first input of Call or Repeat");
            }
            for (int pin = ops[n.op].pins; pin < 3; ++pin)
                if (n.inputs[pin] != -1) return fail("Invalid extra wire");
            sorted.push_back(i);
            marks[i] = 2;
            return {};
        };
        for (int i = 0; i < int(nodes.size()); ++i)
            if (writes(nodes[i].op))
                if (auto s = visit(visit, i); !s) return fail(s.error());
        if (sorted.empty()) return fail("Connect a Write, Set var, action or Return");
        if (sorted.size() != nodes.size()) return fail("Connect or delete unused nodes");
        return sorted;
    }
    Result<std::string> encode() const {
        Alpha::Json::Array items;
        for (const auto& n : nodes) {
            if (n.op < 0 || n.op >= Count || !std::isfinite(n.number)) return fail("Invalid node");
            Alpha::Json::Array inputs;
            for (int pin : n.inputs)
                inputs.emplace_back(pin);
            Alpha::Json::Object record{{"op", ops[n.op].title}, {"x", n.x},           {"y", n.y},
                                       {"field", n.field},      {"number", n.number}, {"inputs", std::move(inputs)}};
            if (n.kind != Kind::Number) record.emplace("type", int(n.kind));
            items.emplace_back(std::move(record));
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
            if (auto* type = item.find("type")) {
                auto k = integer(type);
                if (k < 0 || k > int(Kind::Boolean)) return fail("Invalid graph variable type");
                n.kind = Kind(k);
            }
            if (auto* f = value->getIf<double>())
                n.number = float(*f);
            else if (auto* i = value->getIf<std::int64_t>())
                n.number = float(*i);
            else
                return fail("Invalid constant");
            if (!std::isfinite(n.number)) return fail("Expected a finite constant");
            if (counted(n.op) && (n.number < 1 || n.number > countLimit(n.op) || std::trunc(n.number) != n.number))
                return fail("Invalid event interval or iteration count");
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
} // namespace Editor::Behavior
