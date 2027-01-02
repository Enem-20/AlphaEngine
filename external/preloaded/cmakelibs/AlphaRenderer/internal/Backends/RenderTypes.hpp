#pragma once

#include <Alpha/Contracts/Host.hpp>
#include <Alpha/Contracts/Material.hpp>
#include <Alpha/Contracts/Result.hpp>
#include "Shader.hpp"
#include "VisibilityGrid.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <vector>

struct SDL_Window;

namespace Alpha::Engine::Render {

struct FrameOutput {
    using Publish = void (*)(void*, const std::uint8_t*, unsigned, unsigned, bool);
    static constexpr unsigned maxWidth = 1920, maxHeight = 1080;
    void* context{};
    Publish publish{};
};

// Snapshot-local metadata shared by an opaque group. References point into
// Snapshot::models, whose storage is reserved before any projection starts.
struct MeshVisibility {
    static constexpr unsigned minimumInstances = 512;
    static constexpr unsigned automaticInstances = 4096;
    Vec3 center{}, half{};
    float lodDistance{};
    std::array<const Asset<Model>*, 3> levels{};
    const VisibilityGrid* grid{};
};

struct MeshDraw {
    const Asset<Model>* model{};
    std::array<float, 4> rowX{1, 0, 0, 0}, rowY{0, -1, 0, 0}, rowW{0, 0, -1, 5};
    bool screen{};
    float minimumAspect{};
    const VertexStream* stream{};
    std::array<float, 8>* irradiance{};
};

struct alignas(64) Quad {
    float z;
    std::uint64_t id;
    std::array<float, 8> xy;
    std::array<float, 4> color;
    const Asset<Texture>* texture{};
    std::array<float, 4> uv{0, 0, 1, 1};
    MaterialBlend blend{MaterialBlend::Alpha};
    MaterialFilter filter{MaterialFilter::Linear};
    const ShaderDraw* shader{};
    MeshDraw* mesh{};
    Camera2D camera{};
    std::uint32_t pass{};
    RasterState state{};
    WindowId overlayWindow{};
    bool triangle{};
    std::array<std::uint8_t, 6> coordinates{};
    unsigned visibility = 1;
    std::uint32_t renderTexture = UINT32_MAX;
    const MeshVisibility* gpuVisibility{};

    std::array<float, 2> texCoord(unsigned i) const noexcept {
        return {uv[0] + uv[2] * (coordinates[2*i] / 255.f),
                uv[1] + uv[3] * (coordinates[2*i+1] / 255.f)};
    }

    bool world() const noexcept { return mesh && !mesh->screen; }
};

struct OverlayRange {
    std::size_t sceneEnd, first, end;

    template<class T, class WindowOf>
    static OverlayRange select(std::span<T> items, WindowId window, WindowOf windowOf) {
        const auto n = items.size();
        if (!n || !windowOf(items.back())) return {n, n, n};
        const auto sceneEnd = std::ranges::upper_bound(items, WindowId{}, {}, windowOf);
        const auto range = std::ranges::equal_range(sceneEnd, items.end(), window, {}, windowOf);
        const auto offset = [&](auto it) { return static_cast<std::size_t>(it - items.begin()); };
        return {offset(sceneEnd), offset(range.begin()), offset(range.end())};
    }
};

struct MeshConstants {
    std::array<float, 4> rowX, rowY, rowW, color, uv;
};

// Custom vertex programs use an 80-byte push block. Only the standard instance
// layout has the additional six local-axis colors and enable flag.
struct MeshInstance {
    MeshConstants base;
    std::array<float, 8> irradiance;
};

inline MeshInstance meshInstance(const Quad& item, MeshConstants base) noexcept {
    const auto* light = item.mesh->irradiance;
    return {base, light ? *light : std::array<float, 8>{}};
}

inline MeshConstants meshConstants(const Quad& item, float width, float height) noexcept {
    const auto& mesh = *item.mesh;
    MeshConstants data{mesh.rowX, mesh.rowY, mesh.rowW, item.color, item.uv};
    if (mesh.screen) {
        data.rowX[3] -= item.camera.x;
        data.rowY[3] -= item.camera.y;
        for (float& x : data.rowX) x *= 2.f * item.camera.zoom / width;
        for (float& y : data.rowY) y *= 2.f * item.camera.zoom / height;
        data.rowX[3] -= 1.f;
        data.rowY[3] -= 1.f;
    } else {
        for (float& x : data.rowX) x *= height / width;
    }
    return data;
}

struct PostEffect {
    ProgramPtr program;
    std::array<float, 4> params{1, 1, 1, 1};
    std::string name;
};

enum class GraphKind { Scene, Depth, Fullscreen, Compute };

struct GraphCamera {
    Vec3 position{0, 0, 5}, rotation{};
    float verticalFov{60};
};

struct GraphExtent {
    std::array<std::uint32_t, 2> resolution{};
    double scale = 1;
    bool operator==(const GraphExtent&) const = default;
    std::array<std::uint32_t, 2> size(std::uint32_t width, std::uint32_t height) const noexcept {
        if (resolution[0]) return resolution;
        auto scaled = [this](std::uint32_t x) {
            return static_cast<std::uint32_t>(std::clamp(std::round(x * scale), 1., double(UINT32_MAX)));
        };
        return {scaled(width), scaled(height)};
    }
};

struct GraphNode {
    struct Output {
        std::string target;
        std::uint32_t slot = UINT32_MAX;
    };
    struct Link {
        std::uint32_t node{}, output{};
    };
    GraphKind kind = GraphKind::Scene;
    std::string name, target;
    std::uint32_t slot = UINT32_MAX;
    std::vector<std::uint32_t> inputs;
    ProgramPtr program;
    std::array<float, 4> params{1, 1, 1, 1};
    GraphExtent extent;
    std::uint32_t firstPass{}, passCount{}, level{};
    std::vector<Output> extra;
    std::vector<std::uint32_t> inputOutputs;
    std::string effectName;
    bool selectiveTextures{};

    std::uint32_t& outputSlot(std::size_t i) noexcept { return i ? extra[i - 1].slot : slot; }
    std::uint32_t outputSlot(std::size_t i) const noexcept { return i ? extra[i - 1].slot : slot; }
    bool bufferOutput(std::size_t i) const noexcept {
        return kind == GraphKind::Compute && program && i < program->outputBuffers.size() && program->outputBuffers[i];
    }
    bool bufferInput(std::size_t i) const noexcept {
        return kind == GraphKind::Compute && program && i < program->inputBuffers.size() && program->inputBuffers[i];
    }
    Link link(std::size_t i) const noexcept { return {inputs[i], inputOutputs.empty() ? 0 : inputOutputs[i]}; }
    void connect(Link edge) {
        inputs.push_back(edge.node);
        if (edge.output || !inputOutputs.empty()) {
            inputOutputs.resize(inputs.size());
            inputOutputs.back() = edge.output;
        }
    }
};

struct RenderGraph {
    std::vector<GraphNode> nodes;
    std::uint32_t slots{};
    bool hdr{};

    std::uint32_t inputSlot(const GraphNode& reader, std::size_t index) const noexcept {
        const auto link = reader.link(index);
        return nodes[link.node].outputSlot(link.output);
    }
};

struct FrameStyle {
    std::array<float, 4> background{10.f / 255, 17.f / 255, 32.f / 255, 1.f};
    std::vector<PostEffect> effects;
    std::shared_ptr<const RenderGraph> graph;
};

struct WindowView {
    WindowId id;
    SDL_Window* window;
    Camera2D camera;
    PresentMode presentMode = PresentMode::Fifo;
    std::shared_ptr<const FrameStyle> style;

    void projectInPlace(std::span<Quad> items) const {
        if (camera == Camera2D{}) return;
        for (auto& quad : items) {
            if (quad.overlayWindow) break;
            if (quad.mesh) {
                if (quad.mesh->screen) quad.camera = camera;
                continue;
            }
            for (std::size_t i = 0; i < quad.xy.size(); i += 2) {
                quad.xy[i] = (quad.xy[i] - camera.x) * camera.zoom;
                quad.xy[i + 1] = (quad.xy[i + 1] - camera.y) * camera.zoom;
            }
        }
    }

    std::span<const Quad> project(std::span<const Quad> sorted, std::vector<Quad>& scratch) const {
        if (camera == Camera2D{} || sorted.empty() || sorted.front().overlayWindow) return sorted;
        scratch.assign(sorted.begin(), sorted.end());
        projectInPlace(scratch);
        return scratch;
    }
};

struct Snapshot {
    struct alignas(64) Shard {
        std::vector<Quad> quads;
        bool rejected{};
    };
    std::vector<Shard> shards;
    std::vector<Asset<Texture>> textures;
    std::vector<std::shared_ptr<const Asset<Texture>>> frameAtlases;
    std::vector<Asset<Model>> models;
    std::vector<MeshDraw> meshes;
    std::vector<MeshVisibility> visibility;
    std::unique_ptr<VisibilityGrid> visibilityGrid;
    std::vector<std::array<float,8>> irradiance;
    std::vector<std::shared_ptr<ShaderPacket>> shaders;
    std::vector<Quad> sorted;
    std::shared_ptr<const Snapshot> recording;
    bool groupInstances{};

    explicit Snapshot(std::size_t workers) : shards(workers) {}

    void discard() noexcept {
        for (auto& shard : shards) shard.quads.clear();
        sorted.clear();
        textures.clear();
        frameAtlases.clear();
        models.clear();
        meshes.clear();
        visibility.clear();
        irradiance.clear();
        shaders.clear();
        recording.reset();
        groupInstances = false;
    }

    std::span<const Quad> collect() {
        auto& items = ordered();
        if (&items != &sorted) sorted.swap(items);
        return sorted;
    }

    Status consume(auto&& draw) {
        auto& items = ordered();
        auto result = draw(std::span<Quad>(items));
        items.clear();
        return result;
    }

private:
    static void groupOpaque(std::span<Quad> items) {
        auto eligible = [](const Quad& q) {
            return q.world() && q.blend == MaterialBlend::Opaque && q.mesh->model && !q.shader &&
                   !q.mesh->stream && !q.overlayWindow && q.renderTexture == UINT32_MAX && q.state == RasterState{};
        };
        auto same = [](const Quad& a, const Quad& b) {
            return a.mesh->model == b.mesh->model && a.texture == b.texture && a.filter == b.filter &&
                   bool(a.mesh->irradiance) == bool(b.mesh->irradiance);
        };
        auto order = [](const Quad& a, const Quad& b) {
            if (a.mesh->model != b.mesh->model) return std::less<>{}(a.mesh->model, b.mesh->model);
            if (a.texture != b.texture) return std::less<>{}(a.texture, b.texture);
            if (a.filter != b.filter) return a.filter < b.filter;
            if (bool(a.mesh->irradiance) != bool(b.mesh->irradiance)) return !a.mesh->irradiance;
            return a.z != b.z ? a.z < b.z : a.id < b.id;
        };
        std::size_t start = 0;
        auto flush = [&](std::size_t end) {
            if (end - start > 2 && !std::is_sorted(items.begin() + start, items.begin() + end, order))
                std::sort(items.begin() + start, items.begin() + end, order);
            start = end;
        };
        for (std::size_t i = 0; i < items.size();) {
            if (i > start && items[i].pass != items[start].pass) flush(i);
            if (!eligible(items[i])) {
                flush(i);
                start = ++i;
                continue;
            }
            // Distinct materials at identical depth can depend on the original ID order.
            auto end = i + 1;
            bool barrier = false;
            while (end < items.size() && items[end].pass == items[i].pass && items[end].z == items[i].z) {
                if (!eligible(items[end]) || !same(items[i], items[end])) barrier = true;
                ++end;
            }
            if (barrier) {
                flush(i);
                start = end;
            }
            i = end;
        }
        flush(items.size());
    }

    std::vector<Quad>& ordered() {
        std::size_t size = 0;
        Shard* first = nullptr;
        for (auto& shard : shards) {
            if (!first && !shard.quads.empty()) first = &shard;
            size += shard.quads.size();
        }
        sorted.clear();
        if (!first) return sorted;
        auto& items = first->quads.size() == size ? first->quads : sorted;
        if (&items == &sorted) {
            sorted.reserve(size);
            for (auto& shard : shards) {
                sorted.insert(sorted.end(), shard.quads.begin(), shard.quads.end());
                shard.quads.clear();
            }
        }
        constexpr auto order = [](const Quad& a, const Quad& b) {
            if (a.pass != b.pass) return a.pass < b.pass;
            if (a.overlayWindow != b.overlayWindow) return a.overlayWindow < b.overlayWindow;
            if (a.world() || b.world()) {
                if (a.world() != b.world()) return a.world();
                const bool opaque = a.blend == MaterialBlend::Opaque;
                if (opaque != (b.blend == MaterialBlend::Opaque)) return opaque;
                if (a.z != b.z) return opaque ? a.z < b.z : a.z > b.z;
                return a.id < b.id;
            }
            return a.z == b.z ? a.id < b.id : a.z < b.z;
        };
        if (!std::is_sorted(items.begin(), items.end(), order))
            std::sort(items.begin(), items.end(), order);
        if (groupInstances) groupOpaque(items);
        return items;
    }
};

}
