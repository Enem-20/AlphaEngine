#pragma once
#include <Alpha/Contracts/Result.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <string_view>
#include <string>
#include <vector>

namespace Editor::Shaders {
using Alpha::Engine::fail;
using Alpha::Engine::Result;
using Alpha::Engine::Status;
using Text = std::string_view;
using Vector = std::array<float, 4>;
enum class Op {
    Color,
    Tint,
    Texture,
    UV,
    Normal,
    Checker,
    Add,
    Multiply,
    Blend,
    Invert,
    Clamp,
    Fresnel,
    PBR,
    Shadow,
    Material,
    Depth,
    Scene,
    Bright,
    Blur,
    Bloom,
    Exposure,
    Grade,
    Vignette,
    Tone,
    Antialias,
    Occlusion,
    Screen
};

struct Spec {
    Text name;
    std::array<Text, 2> ports{};
    std::array<Text, 4> labels{};
    Vector defaults{};
    Vector low{};
    Vector high{1, 1, 1, 1};
};
inline constexpr Spec ops[]{
    {"Color", {}, {"Red", "Green", "Blue", "Alpha"}, {.21f, .57f, .86f, 1}, {}, {4, 4, 4, 1}},
    {"Tint"},
    {"Texture"},
    {"UV"},
    {"Normal"},
    {"Checker", {"A", "B"}, {"Tiles"}, {6}, {1}, {80}},
    {"Add", {"A", "B"}},
    {"Multiply", {"A", "B"}},
    {"Mix", {"A", "B"}, {"Weight"}, {.5f}},
    {"Invert", {"Color"}},
    {"Saturate", {"Color"}},
    {"Fresnel", {"Color"}, {"Power", "Strength"}, {4, .5f}, {.1f, 0}, {12, 4}},
    {"PBR",
     {"Base color"},
     {"Roughness", "Metallic", "Ambient", "Intensity"},
     {.34f, .58f, .16f, 4},
     {.04f, 0, 0, 0},
     {1, 1, 1, 20}},
    {"Shadow", {"Color"}, {"Bias", "Radius px", "Strength"}, {.002f, 1, .84f}, {}, {.03f, 5, 1}},
    {"Material", {"Color"}},
    {"Shadow map",
     {},
     {"Light X", "Light Y", "Light Z", "FOV"},
     {2.6f, 3.4f, 5, 106.26f},
     {-30, -30, -30, 5},
     {30, 30, 30, 170}},
    {"Scene", {"Depth (opt)"}},
    {"Bright", {"Image"}, {"Threshold", "Knee"}, {.65f, .2f}, {0, .01f}, {1, 1}},
    {"Blur", {"Image"}, {"Radius X", "Radius Y"}, {2, 0}, {}, {12, 12}},
    {"Bloom", {"Scene", "Glow"}, {"Strength"}, {.34f}, {}, {4}},
    {"Exposure", {"Image"}, {"Stops"}, {0}, {-6}, {6}},
    {"Grade", {"Image"}, {"Contrast", "Saturation", "Warmth"}, {1, 1, 0}, {0, 0, -1}, {3, 3, 1}},
    {"Vignette", {"Image"}, {"Strength", "Inner radius"}, {.48f, .21f}, {}, {1, .66f}},
    {"ACES", {"Image"}, {"Exposure"}, {1}, {.01f}, {8}},
    {"Edge AA", {"Image"}, {"Threshold", "Blend"}, {.13f, .65f}, {.01f, 0}, {1, 1}},
    {"SSAO", {"Image"}, {"Radius px", "Range", "Bias", "Strength"}, {12, 2, .035f, .8f}, {1,.05f,0,0}, {64,16,.5f,2}},
    {"Screen", {"Image"}}};
static_assert(std::size(ops) == int(Op::Screen) + 1);
inline const Spec& spec(Op op) {
    return ops[int(op)];
}
inline bool render(Op op) {
    return op >= Op::Depth;
}
inline bool terminal(Op op) {
    return op == Op::Material || op == Op::Screen;
}
struct Node {
    int id{};
    Op op{};
    int x{}, y{};
    std::array<int, 2> inputs{};
    Vector values{};
    bool operator==(const Node&) const = default;
};
struct Graph {
    static constexpr int limit = 64;
    std::vector<Node> nodes;
    std::string texture;
    enum Map { Normal, Metallic, Roughness, MapCount };
    static constexpr std::array<Text, MapCount> samplers{"normalMap", "metallicMap", "roughnessMap"};
    static constexpr std::array<Text, MapCount> mapNames{"Normal", "Metallic", "Roughness"};
    std::array<std::string, MapCount> maps;
    bool hdr{};
    Vector origin{}, scale{1, 1, 1, 1}, eye{0, 0, 5, 1};
    bool operator==(const Graph&) const = default;
    auto* get(this auto& self, int id) {
        auto it = std::ranges::find(self.nodes, id, &Node::id);
        return it == self.nodes.end() ? nullptr : &*it;
    }
    const Node* first(Op op) const {
        auto it = std::ranges::find(nodes, op, &Node::op);
        return it == nodes.end() ? nullptr : &*it;
    }
    int add(Op op, int x, int y, int a = 0, int b = 0) {
        if (nodes.size() >= limit || ((terminal(op) || op == Op::Depth || op == Op::Scene) && first(op))) return 0;
        int id = 1;
        while (get(id)) ++id;
        nodes.push_back({id, op, x, y, {a, b}, spec(op).defaults});
        return id;
    }
    void connectShadowMap() {
        const auto* scene = first(Op::Scene);
        if (!scene || scene->inputs[0] || !first(Op::Shadow)) return;
        const int id = scene->id;
        const auto* map = first(Op::Depth);
        const int depth = map ? map->id : add(Op::Depth, scene->x, std::max(-32768, scene->y - 96));
        if (depth) get(id)->inputs[0] = depth;
    }
    void remove(int id) {
        auto* item = get(id);
        if (!item || terminal(item->op)) return;
        std::erase_if(nodes, [id](const Node& n) { return n.id == id; });
        for (auto& node : nodes)
            for (auto& slot : node.inputs)
                if (slot == id) slot = 0;
    }
    using Order = std::vector<int>;
    Result<Order> order(int target, bool complete = true) const {
        std::array<unsigned char, limit + 1> mark{};
        Order sorted;
        auto visit = [&](auto&& self, int id) -> Status {
            auto* node = get(id);
            if (!node || id < 1 || id > limit) return fail("Missing graph node");
            if (mark[id] == 1) return fail("Cycle in graph");
            if (mark[id] == 2) return {};
            mark[id] = 1;
            for (int i = 0; i < 2; ++i) {
                auto input = node->inputs[i];
                auto label = spec(node->op).ports[i];
                if (!input) {
                    if (complete && !label.empty() && node->op != Op::Scene)
                        return fail(std::string(spec(node->op).name) + " needs " + std::string(label));
                    continue;
                }
                auto* prev = get(input);
                if (!prev || label.empty() || terminal(prev->op) || render(prev->op) != render(node->op) ||
                    (prev->op == Op::Depth) != (node->op == Op::Scene))
                    return fail("Incompatible graph ports");
                if (auto s = self(self, input); !s) return s;
            }
            mark[id] = 2;
            sorted.push_back(id);
            return {};
        };
        if (auto s = visit(visit, target); !s) return fail(s.error());
        return sorted;
    }
    Status link(int source, int owner, int port) {
        auto* target = get(owner);
        if (!target || port < 0 || port >= 2 || spec(target->op).ports[port].empty()) return fail("Unknown port");
        int old = target->inputs[port];
        target->inputs[port] = source;
        if (auto s = order(owner, false); !s) {
            target->inputs[port] = old;
            return fail(s.error());
        }
        return {};
    }
    Status validate() const {
        std::array<bool, limit + 1> seen{};
        for (auto& node : nodes) {
            if (node.id < 1 || node.id > limit || seen[node.id] || unsigned(node.op) >= std::size(ops))
                return fail("Invalid graph ID or operation");
            seen[node.id] = true;
            if ((terminal(node.op) || node.op == Op::Depth || node.op == Op::Scene) && first(node.op) != &node)
                return fail("Duplicate graph endpoint");
            const auto& op = spec(node.op);
            for (int i = 0; i < 4; ++i) {
                float v = node.values[i];
                if (!std::isfinite(v) || (!op.labels[i].empty() && (v < op.low[i] || v > op.high[i])))
                    return fail("Parameter outside range on " + std::string(op.name));
            }
            if (auto result = order(node.id, false); !result) return fail(result.error());
        }
        if (!first(Op::Material) || !first(Op::Screen)) return fail("Graph is missing output nodes");
        for (unsigned i = 0; i < 3; ++i)
            if (!(scale[i] > 0 && scale[i] <= 10000 && std::abs(origin[i]) <= 10000 && std::abs(eye[i]) <= 10000))
                return fail("Invalid object transform or eye");
        return {};
    }
    static Graph preset(bool lit = true) {
        Graph g;
        int color = g.add(Op::Color, 28, 66);
        int tint = g.add(Op::Tint, 28, 190);
        int base = g.add(Op::Multiply, 212, 100, color, tint);
        if (lit) base = g.add(Op::PBR, 392, 100, base);
        g.add(Op::Material, lit ? 574 : 392, 100, base);
        int scene = g.add(Op::Scene, 24, 108);
        int final = scene;
        if (lit) {
            int bright = g.add(Op::Bright, 191, 248, scene);
            int x = g.add(Op::Blur, 356, 248, bright);
            int y = g.add(Op::Blur, 520, 248, x);
            g.get(y)->values = {0, 2};
            final = g.add(Op::Bloom, 520, 95, scene, y);
            final = g.add(Op::Tone, 695, 95, final);
        }
        g.add(Op::Screen, lit ? 870 : 196, 95, final);
        return g;
    }
    static Graph shadows() {
        Graph g;
        auto base = g.add(Op::Color, 24, 80);
        auto pbr = g.add(Op::PBR, 200, 80, base);
        auto shadow = g.add(Op::Shadow, 376, 80, pbr);
        g.add(Op::Material, 552, 80, shadow);
        auto dep = g.add(Op::Depth, 24, 80);
        auto scene = g.add(Op::Scene, 200, 80, dep);
        auto aa = g.add(Op::Antialias, 376, 80, scene);
        g.add(Op::Screen, 552, 80, aa);
        g.origin = {0, 0, -2, 0};
        g.scale = {20, 20, 1, 1};
        return g;
    }
};
}
