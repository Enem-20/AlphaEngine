#include "GraphicsPlan.hpp"
#include <queue>

namespace Alpha::Engine::Render {
namespace {

Result<std::vector<std::string>> bindings(const GraphSource& source) {
    auto paths = source.inputs;
    const auto& node = source.node;
    const auto* program = node.program.get();
    if (node.kind == GraphKind::Compute && source.enabled) {
        if (!program || program->computeOutputs.size() != 1 + node.extra.size())
            return fail("Compute targets must match the reflected writable resources");
        if (!source.named.empty()) {
            for (const auto& name : program->computeInputs) {
                auto it = source.named.find(name);
                if (it == source.named.end()) return fail("Missing compute input " + name);
                paths.push_back(it->second);
            }
            if (source.named.size() != paths.size()) return fail("Unexpected compute input");
        }
        if (paths.size() != program->computeInputs.size())
            return fail("Compute inputs must match the reflected samplers and buffers");
        return paths;
    }
    if (!node.extra.empty() && node.kind != GraphKind::Compute)
        return fail("Only compute passes support multiple targets");
    if (program && !program->computeOutputs.empty()) return fail("Expected a graphics shader");
    if (!source.named.empty()) {
        if (source.named.size() == 1 && node.kind != GraphKind::Fullscreen) {
            paths.push_back(source.named.begin()->second);
        } else {
            auto base = source.named.find("albedo");
            if (base == source.named.end()) return fail("Named inputs require albedo");
            paths.push_back(base->second);
            if (source.enabled && program && node.kind == GraphKind::Fullscreen) {
                paths.resize(1 + program->samplerCount);
                for (const auto& field : program->fields) {
                    if (field.kind != ShaderKind::Sampler) continue;
                    auto image = source.named.find(field.name);
                    if (image == source.named.end()) return fail("Missing input " + field.name);
                    paths[field.index + 1] = image->second;
                }
            }
            if (source.enabled && paths.size() != source.named.size()) return fail("Unexpected named input");
        }
    }
    if (node.kind == GraphKind::Fullscreen || node.kind == GraphKind::Compute) {
        if (paths.empty()) return fail("A fullscreen pass needs an input");
        if (program && program->wordCount) return fail("Use the second shade argument for fullscreen parameters");
        if (source.enabled && paths.size() != 1 + (program ? program->samplerCount : 0))
            return fail("Input count does not match albedo and reflected samplers");
    } else if (paths.size() > 1 && !node.selectiveTextures) return fail("Use textures for per-object bindings");
    return paths;
}

void allocate(RenderGraph& graph) {
    auto& nodes = graph.nodes;
    std::vector<std::uint32_t> last(nodes.size());
    for (std::uint32_t i = 0; i < nodes.size(); ++i) {
        auto& node = nodes[i];
        node.level = 0;
        for (auto input : node.inputs) node.level = std::max(node.level, nodes[input].level + 1);
        last[i] = node.level;
        for (auto input : node.inputs) last[input] = std::max(last[input], node.level);
    }
    std::vector<GraphNode::Link> owners;
    for (std::uint32_t i = 0; i + 1 < nodes.size(); ++i) {
        auto& node = nodes[i];
        for (std::uint32_t j = 0; j <= node.extra.size(); ++j) {
            auto it = std::ranges::find_if(owners, [&](auto owner) {
                const auto& previous = nodes[owner.node];
                return last[owner.node] < node.level && node.extent == previous.extent &&
                    node.bufferOutput(j) == previous.bufferOutput(owner.output) &&
                    (node.kind == GraphKind::Depth) == (previous.kind == GraphKind::Depth) &&
                    (node.kind == GraphKind::Compute) == (previous.kind == GraphKind::Compute);
            });
            node.outputSlot(j) = static_cast<std::uint32_t>(it - owners.begin());
            if (it == owners.end()) owners.push_back({i, j});
            else *it = {i, j};
        }
    }
    graph.slots = static_cast<std::uint32_t>(owners.size());
}

RenderGraph compact(const RenderGraph& source, const GraphicsProfile& profile) {
    const auto& nodes = source.nodes;
    std::vector<GraphNode::Link> aliases(nodes.size());
    std::vector<std::uint32_t> indices(nodes.size());
    std::vector<bool> live(nodes.size());
    auto resolve = [&](GraphNode::Link link) {
        return aliases[link.node].node == link.node ? link : aliases[link.node];
    };
    for (std::uint32_t i = 0; i < nodes.size(); ++i) {
        const auto& node = nodes[i];
        const auto& key = node.effectName.empty() ? node.name : node.effectName;
        aliases[i] = {i};
        if ((node.kind != GraphKind::Fullscreen && node.kind != GraphKind::Compute) || node.inputs.empty() ||
            (profile.postProcessing && profile.allowsEffect(key))) continue;
        const bool buffer = node.bufferOutput(0);
        if (node.kind == GraphKind::Compute && node.program &&
            std::ranges::any_of(node.program->outputBuffers, [&](bool value) { return value != buffer; })) continue;
        auto input = resolve(node.link(0));
        while (nodes[input.node].bufferOutput(input.output) != buffer && !nodes[input.node].inputs.empty())
            input = resolve(nodes[input.node].link(0));
        if (nodes[input.node].bufferOutput(input.output) == buffer) aliases[i] = input;
    }
    live.back() = true;
    for (auto i = nodes.size(); i--;) {
        if (!live[i]) continue;
        if (aliases[i].node != i) live[aliases[i].node] = true;
        else for (auto input : nodes[i].inputs) live[aliases[input].node] = true;
    }
    RenderGraph out;
    out.nodes.reserve(std::ranges::count(live, true));
    for (std::uint32_t i = 0; i < nodes.size(); ++i) {
        if (!live[i]) continue;
        indices[i] = static_cast<std::uint32_t>(out.nodes.size());
        auto& node = out.nodes.emplace_back(nodes[i]);
        node.inputs.clear();
        node.inputOutputs.clear();
        auto connect = [&](GraphNode::Link link) { node.connect({indices[link.node], link.output}); };
        if (aliases[i].node != i) {
            node.program.reset();
            node.params = {1, 1, 1, 1};
            connect(aliases[i]);
        } else {
            for (std::size_t j = 0; j < nodes[i].inputs.size(); ++j) connect(resolve(nodes[i].link(j)));
            if ((node.kind == GraphKind::Fullscreen || node.kind == GraphKind::Compute) && node.program) {
                const auto& key = node.effectName.empty() ? node.name : node.effectName;
                auto setting = std::ranges::find(profile.overrides, key, &GraphicsProfile::Override::name);
                if (setting != profile.overrides.end() && setting->params) node.params = *setting->params;
            }
        }
    }
    allocate(out);
    return out;
}

}

Result<RenderGraph> compileGraph(std::span<const GraphSource> source) {
    if (source.empty() || source.size() >= UINT32_MAX) return fail("Invalid graph size");
    std::map<std::string_view, GraphNode::Link> writers;
    std::map<std::string_view, std::uint32_t> names;
    GraphicsProfile options;
    for (std::uint32_t i = 0; i < source.size(); ++i) {
        const auto& node = source[i].node;
        if (node.extra.size() >= UINT32_MAX - writers.size()) return fail("Too many graph targets");
        for (std::uint32_t j = 0; j <= node.extra.size(); ++j) {
            const auto& path = j ? node.extra[j - 1].target : node.target;
            if (path == "screen" && node.kind != GraphKind::Fullscreen) return fail("Expected fullscreen output");
            if (!writers.emplace(path, GraphNode::Link{i, j}).second) return fail("Multiple writers for target " + path);
        }
        if (!names.emplace(node.name, i).second) return fail("Duplicate graph pass " + node.name);
        if (!source[i].enabled) options.overrides.push_back({node.name, false});
    }
    auto display = writers.find("screen");
    if (display == writers.end()) return fail("Render graph must write screen");
    std::vector<std::vector<std::uint32_t>> readers(source.size());
    std::vector<std::vector<GraphNode::Link>> inputs(source.size());
    std::vector<std::size_t> remaining(source.size());
    std::vector<std::uint32_t> levels(source.size()), remap(source.size());
    using Work = std::pair<std::uint32_t, std::uint32_t>;
    std::priority_queue<Work, std::vector<Work>, std::greater<>> ready;
    for (std::uint32_t i = 0; i < source.size(); ++i) {
        auto paths = bindings(source[i]);
        if (!paths) return fail(source[i].node.name + ": " + paths.error());
        for (const auto& path : *paths) {
            auto it = writers.find(path);
            if (it == writers.end()) return fail(source[i].node.name + ": unknown target " + path);
            if (path == "screen") return fail("screen cannot be used as an input");
            const auto& writer = source[it->second.node].node;
            if (writer.bufferOutput(it->second.output) != source[i].node.bufferInput(inputs[i].size()))
                return fail(source[i].node.name + ": incompatible image and structured buffer binding for " + path);
            inputs[i].push_back(it->second);
            readers[it->second.node].push_back(i);
        }
        remaining[i] = inputs[i].size();
        if (!remaining[i]) ready.emplace(0, i);
    }
    RenderGraph sorted;
    sorted.nodes.reserve(source.size());
    std::size_t done = 0;
    while (!ready.empty()) {
        const auto [level, index] = ready.top();
        ready.pop();
        ++done;
        if (index == display->second.node) continue;
        remap[index] = static_cast<std::uint32_t>(sorted.nodes.size());
        auto& next = sorted.nodes.emplace_back(source[index].node);
        for (auto input : inputs[index]) next.connect({remap[input.node], input.output});
        for (auto reader : readers[index]) {
            levels[reader] = std::max(levels[reader], level + 1);
            if (--remaining[reader] == 0) ready.emplace(levels[reader], reader);
        }
    }
    if (done != source.size()) return fail("Cyclic dependency in render graph");
    auto& screen = sorted.nodes.emplace_back(source[display->second.node].node);
    for (auto input : inputs[display->second.node]) screen.connect({remap[input.node], input.output});
    return compact(sorted, options);
}

std::shared_ptr<const RenderGraph> filterGraph(const RenderGraph& graph, const GraphicsProfile& profile) {
    return std::make_shared<RenderGraph>(compact(graph, profile));
}

}
