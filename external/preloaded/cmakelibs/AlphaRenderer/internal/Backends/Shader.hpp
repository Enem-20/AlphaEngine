#pragma once

#include "ShadowPlan.hpp"
#include <Alpha/Contracts/ComponentView.hpp>
#include <Alpha/Contracts/Transform.hpp>
#include <Alpha/Contracts/Host.hpp>
#include <Alpha/Contracts/Material.hpp>
#include <array>
#include <memory>
#include <map>
#include <limits>
#include <span>
#include <cstdint>
#include <string>
#include <vector>

namespace Alpha::Engine::Render {

struct ShaderLimits {
    std::size_t words = std::numeric_limits<std::size_t>::max();
    std::size_t samplers = std::numeric_limits<std::size_t>::max();
    bool compute{}, geometry{}, tessellation{}, wireframe{}, stencil{};
    GpuVisibility gpuVisibility{GpuVisibility::Off};
    std::uint16_t indexedTextures{};
    std::uint32_t storageImages{}, vertexAttributes{16}, vertexStride{2048}, storageBuffers{};
    std::array<std::uint32_t, 2> computeGroup{UINT32_MAX, UINT32_MAX};
    std::uint32_t computeInvocations{UINT32_MAX}, computeResources{UINT32_MAX};
    std::size_t vertexWords = std::numeric_limits<std::size_t>::max();
    bool operator==(const ShaderLimits&) const = default;
};

struct VertexStream {
    std::vector<float> data;
    std::vector<std::uint32_t> widths;
    std::uint32_t stride{};
    std::uint64_t version{};
    unsigned skinJoints{};
};

enum class ShaderKind { Float, Int, Bool, Vec2, Vec3, Vec4, Sampler };

struct ShaderField {
    std::string name;
    ShaderKind kind;
    std::size_t index;
    std::size_t count{1}, stride{}, rows{1};
};

struct ShaderAttribute {
    std::string name;
    std::uint32_t location, components;
    bool operator==(const ShaderAttribute&) const = default;
};

struct ShaderStage {
    std::vector<std::uint32_t> spirv;
    std::array<std::string, 4> profiles;
};

struct ShaderProgram {
    static constexpr std::size_t maxPushWords = 12;
    std::uint64_t version{};
    std::vector<std::uint32_t> spirv;
    std::string glsl;
    std::array<std::string, 4> profiles;
    std::vector<ShaderField> fields;
    std::size_t samplerCount{};
    std::string path;
    bool extended{}, lighting{};
    std::size_t wordCount{}, uniformWords{};
    ShaderStage vertex, geometry, hull, domain;
    std::vector<ShaderAttribute> attributes;
    std::array<std::uint32_t, 3> localSize{};
    std::vector<std::string> computeInputs, computeOutputs;
    std::vector<bool> inputBuffers, outputBuffers;

    bool hasMaterialSet() const noexcept { return extended && (uniformWords || samplerCount); }
    bool supportsCompute(const ShaderLimits&) const noexcept;
};

struct ShaderDraw {
    const ShaderProgram* program{};
    std::span<std::uint32_t> words;
    std::span<const Asset<Texture>*> textures;
    const ShadowPlan* shadows{};
    // Only validated importer streams opt into the built-in skinning passes.
    // The material packet owns this entry for the lifetime of the draw.
    const std::shared_ptr<const VertexStream>* skin{};

    std::span<const std::uint32_t> pushConstants() const noexcept {
        return words.subspan(program->uniformWords);
    }
};

using ProgramPtr = std::shared_ptr<const ShaderProgram>;
Result<ProgramPtr> loadShader(const ResourceAccess&, const std::string&, const ProgramPtr&, bool vulkan,
                              ShaderLimits limits = {}, bool compute = false);

struct ShaderPacket {
    ProgramPtr program;
    std::vector<ShaderDraw> draws;
    std::map<std::uint64_t, std::shared_ptr<const VertexStream>> streams;
    std::map<std::string, Asset<Texture>, std::less<>> images;
    std::vector<std::uint32_t> words;
    std::vector<const Asset<Texture>*> textures;
    std::shared_ptr<const ShadowPlan> shadows;

    Status prepare(ProgramPtr, std::size_t count);
};

class ShaderPlan {
    struct Input {
        std::size_t component;
        const ComponentField* field;
    };
    std::vector<const void*> schemas_;
    std::vector<Input> inputs_;
    std::uint64_t version_{};

    Status build(const ShaderProgram&, std::span<const ComponentView>);
public:
    Status capture(const ResourceAccess&, ComponentReader, std::span<const std::string> names,
                   ShaderPacket&, std::vector<ComponentView>& scratch, const ShaderPacket* fallback,
                   std::span<const MaterialParameter> parameters = {});
};

}
