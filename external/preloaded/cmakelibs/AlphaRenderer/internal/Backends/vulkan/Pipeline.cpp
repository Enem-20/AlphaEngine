#include "Pipeline.hpp"
#include "Textures.hpp"
#include "SpriteStream.hpp"
#include "Attachment.hpp"
#include "VulkanCheck.hpp"

#include <cstddef>
#include <cstdint>

namespace Alpha::Engine::Render {

bool isSrgb(VkFormat format) noexcept {
    return format == VK_FORMAT_B8G8R8A8_SRGB || format == VK_FORMAT_R8G8B8A8_SRGB ||
           format == VK_FORMAT_A8B8G8R8_SRGB_PACK32 || format == VK_FORMAT_B8G8R8_SRGB ||
           format == VK_FORMAT_R8G8B8_SRGB;
}

namespace {

constexpr std::uint32_t vertexCode[] =
#include "quad.vert.inc"
;
constexpr std::uint32_t spriteCode[] =
#include "sprite.vert.inc"
;
constexpr std::uint32_t instanceCode[] =
#include "instances.vert.inc"
;
constexpr std::uint32_t instanceFragment[] =
#include "instances.frag.inc"
;
constexpr std::uint32_t indexedSpriteVertex[] =
#include "indexed_sprite.vert.inc"
;
constexpr std::uint32_t indexedSpriteFragment[] =
#include "indexed_sprite.frag.inc"
;
constexpr std::uint32_t indexedInstanceVertex[] =
#include "indexed_instances.vert.inc"
;
constexpr std::uint32_t indexedInstanceFragment[] =
#include "indexed_instances.frag.inc"
;
constexpr std::uint32_t meshCode[] =
#include "mesh.vert.inc"
;
constexpr std::uint32_t shadowVertex[] =
#include "shadow.vert.inc"
;
constexpr std::uint32_t shadowFragment[] =
#include "shadow.frag.inc"
;
constexpr std::uint32_t shadowCutoutVertex[] =
#include "shadow_cutout.vert.inc"
;
constexpr std::uint32_t shadowSkinVertex[] =
#include "shadow_skin.vert.inc"
;
constexpr std::uint32_t shadowSkinCutoutVertex[] =
#include "shadow_skin_cutout.vert.inc"
;
constexpr std::uint32_t shadowCutoutFragment[] =
#include "shadow_cutout.frag.inc"
;
constexpr std::uint32_t fragmentCode[] =
#include "quad.frag.inc"
;

struct Shader {
    VkDevice device;
    VkShaderModule module{};

    explicit Shader(VkDevice dev) : device(dev) {}

    Status init(std::span<const std::uint32_t> code, bool indexed) {
        const auto version = indexed ? 0x00010500u : 0x00010000u;
        if (code.size() < 5 || code[0] != 0x07230203 || code[1] != version || !code[3] || code[4])
            return fail(indexed ? "Expected a SPIR-V 1.5 indexed shader module" : "Expected a SPIR-V 1.0 shader module");
        VkShaderModuleCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        info.codeSize = code.size_bytes();
        info.pCode = code.data();
        return createHandle(module, "vkCreateShaderModule", vkCreateShaderModule, device, &info);
    }

    Shader(const Shader&) = delete;
    Shader& operator=(const Shader&) = delete;
    ~Shader() { vkDestroyShaderModule(device, module, nullptr); }
};

Status createPass(VkDevice device, VkFormat format, VkFormat depth, VkSampleCountFlagBits samples,
                  bool offscreen, VkRenderPass& pass) {
    const bool resolve = samples != VK_SAMPLE_COUNT_1_BIT;
    const bool hasDepth = depth != VK_FORMAT_UNDEFINED;
    if (!hasDepth && resolve) return fail("Multisample pass requires a depth attachment");
    const auto output = offscreen ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    const VkAttachmentDescription attachments[]{
        {0, format, samples, VK_ATTACHMENT_LOAD_OP_CLEAR,
         resolve ? VK_ATTACHMENT_STORE_OP_DONT_CARE : VK_ATTACHMENT_STORE_OP_STORE,
         VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE, VK_IMAGE_LAYOUT_UNDEFINED,
         resolve ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : output},
        {0, depth, samples, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_DONT_CARE,
         hasStencil(depth) ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_DONT_CARE,
         VK_ATTACHMENT_STORE_OP_DONT_CARE,
         VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL},
        {0, format, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_STORE,
         VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE,
         VK_IMAGE_LAYOUT_UNDEFINED, output}};
    const VkAttachmentReference reference{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    const VkAttachmentReference depthReference{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    const VkAttachmentReference resolveReference{2, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &reference;
    subpass.pResolveAttachments = resolve ? &resolveReference : nullptr;
    if (hasDepth) subpass.pDepthStencilAttachment = &depthReference;
    constexpr VkPipelineStageFlags stages = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
        VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    constexpr VkAccessFlags writes = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
        VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    const VkSubpassDependency dependencies[]{
        {VK_SUBPASS_EXTERNAL, 0, offscreen ? VkPipelineStageFlags{VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT} : stages, stages,
         offscreen ? writes | VK_ACCESS_SHADER_READ_BIT : writes,
         VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
         VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, 0},
        {0, VK_SUBPASS_EXTERNAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
         VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
         VK_ACCESS_SHADER_READ_BIT, 0}};
    const VkRenderPassCreateInfo info{
        VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, nullptr, 0, resolve ? 3u : hasDepth ? 2u : 1u, attachments,
        1, &subpass, offscreen ? 2u : 1u, dependencies};
    return createHandle(pass, "vkCreateRenderPass", vkCreateRenderPass, device, &info);
}

enum class Geometry { Sprite, IndexedSprite, Effect, ScreenMesh, WorldMesh, IndexedWorldMesh, Shadow, ShadowCutout };

VkCompareOp comparison(Compare value) {
    switch (value) {
    case Compare::Never: return VK_COMPARE_OP_NEVER;
    case Compare::Less: return VK_COMPARE_OP_LESS;
    case Compare::Equal: return VK_COMPARE_OP_EQUAL;
    case Compare::LessEqual: return VK_COMPARE_OP_LESS_OR_EQUAL;
    case Compare::Greater: return VK_COMPARE_OP_GREATER;
    case Compare::NotEqual: return VK_COMPARE_OP_NOT_EQUAL;
    case Compare::GreaterEqual: return VK_COMPARE_OP_GREATER_OR_EQUAL;
    default: return VK_COMPARE_OP_ALWAYS;
    }
}

VkStencilOp stencilOp(StencilOp value) {
    switch (value) {
    case StencilOp::Zero: return VK_STENCIL_OP_ZERO;
    case StencilOp::Replace: return VK_STENCIL_OP_REPLACE;
    case StencilOp::Increment: return VK_STENCIL_OP_INCREMENT_AND_CLAMP;
    case StencilOp::Decrement: return VK_STENCIL_OP_DECREMENT_AND_CLAMP;
    case StencilOp::Invert: return VK_STENCIL_OP_INVERT;
    case StencilOp::IncrementWrap: return VK_STENCIL_OP_INCREMENT_AND_WRAP;
    case StencilOp::DecrementWrap: return VK_STENCIL_OP_DECREMENT_AND_WRAP;
    default: return VK_STENCIL_OP_KEEP;
    }
}

VkPipelineDepthStencilStateCreateInfo depthState(const RasterState& state, bool world, MaterialBlend mode) {
    const auto test = state.depth != Compare::Auto ? state.depth : world ? Compare::LessEqual : Compare::Off;
    const bool write = state.depthWrite < 0 ? world && mode == MaterialBlend::Opaque && test != Compare::Off
                                           : state.depthWrite != 0;
    VkPipelineDepthStencilStateCreateInfo depth{};
    depth.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depth.depthTestEnable = test != Compare::Off || write;
    depth.depthWriteEnable = write;
    depth.depthCompareOp = comparison(test);
    depth.stencilTestEnable = state.stencil != Compare::Off;
    depth.front = depth.back = {stencilOp(state.fail), stencilOp(state.pass), stencilOp(state.depthFail),
                                comparison(state.stencil), 0, 0, 0};
    return depth;
}

VkPipelineColorBlendAttachmentState colorState(MaterialBlend mode, VkColorComponentFlags mask) {
    VkPipelineColorBlendAttachmentState color{
        VK_TRUE, VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_OP_ADD,
        VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_OP_ADD, mask};
    switch (mode) {
    case MaterialBlend::Alpha: break;
    case MaterialBlend::Opaque: color.blendEnable = VK_FALSE; break;
    case MaterialBlend::Additive: color.dstColorBlendFactor = VK_BLEND_FACTOR_ONE; break;
    case MaterialBlend::Premultiplied: color.srcColorBlendFactor = VK_BLEND_FACTOR_ONE; break;
    case MaterialBlend::Multiply:
        color.srcColorBlendFactor = VK_BLEND_FACTOR_DST_COLOR;
        color.dstColorBlendFactor = VK_BLEND_FACTOR_ZERO;
        break;
    case MaterialBlend::Screen:
        color.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
        color.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
        break;
    }
    return color;
}

Status createPipelines(VkDevice device, VkPipelineCache cache, VkFormat format, VkSampleCountFlagBits count,
                       VkRenderPass pass, VkPipelineLayout layout, std::span<const std::uint32_t> code,
                       Geometry geometry, std::span<VkPipeline> pipelines, std::size_t firstBlend = 0,
                       const ShaderProgram* shader = nullptr, const RasterState& state = {}, bool skin=false) {
    const bool cutout = geometry == Geometry::ShadowCutout;
    const bool shadow = geometry == Geometry::Shadow || cutout;
    const bool world = geometry == Geometry::WorldMesh || geometry == Geometry::IndexedWorldMesh;
    const bool mesh = geometry == Geometry::ScreenMesh || world || shadow;
    const bool sprite = geometry == Geometry::Sprite || geometry == Geometry::IndexedSprite;
    const bool indexed = geometry == Geometry::IndexedSprite || geometry == Geometry::IndexedWorldMesh;
    const bool tessellate = shader && !shader->hull.spirv.empty();
    if (shader && tessellate != !shader->domain.spirv.empty())
        return fail("Tessellation requires both the hull and domain stages");
    if (!mesh && shader && (!shader->vertex.spirv.empty() || !shader->geometry.spirv.empty() || tessellate))
        return fail("Custom vertex, geometry and tessellation stages require mesh geometry");

    Shader vertex(device), fragment(device), hull(device), domain(device), geometryShader(device);
    std::array<VkPipelineShaderStageCreateInfo, 5> stages{};
    std::uint32_t stageCount{};
    auto addStage = [&](Shader& module, VkShaderStageFlagBits stage, std::span<const std::uint32_t> input,
                        const VkSpecializationInfo* specialization = nullptr) -> Status {
        if (auto status = module.init(input, indexed); !status) return status;
        stages[stageCount++] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0,
                                stage, module.module, "main", specialization};
        return {};
    };
    std::span<const std::uint32_t> vs = mesh ? std::span<const std::uint32_t>(meshCode)
                                            : std::span<const std::uint32_t>(vertexCode);
    const bool instanced = world && !shader;
    if (geometry == Geometry::IndexedWorldMesh) {
        vs = indexedInstanceVertex;
        code = indexedInstanceFragment;
    } else if (geometry == Geometry::IndexedSprite) {
        vs = indexedSpriteVertex;
        code = indexedSpriteFragment;
    } else if (instanced) {
        vs = instanceCode;
        code = instanceFragment;
    }
    if (geometry == Geometry::Sprite) vs = spriteCode;
    if (shadow) vs = shadowVertex;
    if (cutout) vs = shadowCutoutVertex;
    if (skin) vs = cutout ? std::span<const std::uint32_t>(shadowSkinCutoutVertex)
                          : std::span<const std::uint32_t>(shadowSkinVertex);
    if (shader && !shader->vertex.spirv.empty()) vs = shader->vertex.spirv;
    if (auto status = addStage(vertex, VK_SHADER_STAGE_VERTEX_BIT, vs); !status) return status;
    if (tessellate) {
        auto status = addStage(hull, VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT, shader->hull.spirv);
        if (!status) return status;
        status = addStage(domain, VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT, shader->domain.spirv);
        if (!status) return status;
    }
    if (shader && !shader->geometry.spirv.empty()) {
        auto status = addStage(geometryShader, VK_SHADER_STAGE_GEOMETRY_BIT, shader->geometry.spirv);
        if (!status) return status;
    }

    const VkBool32 decode = isSrgb(format);
    const VkSpecializationMapEntry entry{0, 0, sizeof(decode)};
    const VkSpecializationInfo specialization{1, &entry, sizeof(decode), &decode};
    if (auto status = addStage(fragment, VK_SHADER_STAGE_FRAGMENT_BIT, code, shadow ? nullptr : &specialization); !status)
        return status;

    VkPipelineVertexInputStateCreateInfo vertices{};
    vertices.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    VkVertexInputBindingDescription bindings[3]{{0, sizeof(ModelVertex), VK_VERTEX_INPUT_RATE_VERTEX},
                                                {1, 0, VK_VERTEX_INPUT_RATE_VERTEX}};
    constexpr VkVertexInputAttributeDescription base[]{
        {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(ModelVertex, x)},
        {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(ModelVertex, nx)},
        {2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(ModelVertex, u)}};
    constexpr VkVertexInputAttributeDescription masked[]{base[0], base[2]};
    std::vector<VkVertexInputAttributeDescription> attributes;
    constexpr auto binding = vulkan::SpriteStream::binding;
    constexpr VkVertexInputBindingDescription spriteBinding{binding, sizeof(SpriteInstance), VK_VERTEX_INPUT_RATE_INSTANCE};
    constexpr VkVertexInputAttributeDescription spriteAttributes[]{
        {0, binding, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(SpriteInstance, xy)},
        {1, binding, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(SpriteInstance, xy) + 4 * sizeof(float)},
        {2, binding, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(SpriteInstance, color)},
        {3, binding, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(SpriteInstance, uv)}};
    if (sprite) {
        bindings[0] = spriteBinding;
        vertices.vertexBindingDescriptionCount = 1;
        vertices.pVertexBindingDescriptions = bindings;
        vertices.vertexAttributeDescriptionCount = std::size(spriteAttributes);
        vertices.pVertexAttributeDescriptions = spriteAttributes;
    } else if (mesh) {
        vertices.vertexBindingDescriptionCount = 1;
        vertices.pVertexBindingDescriptions = bindings;
        vertices.vertexAttributeDescriptionCount = cutout ? std::size(masked) : shadow ? 1 : std::size(base);
        vertices.pVertexAttributeDescriptions = cutout ? masked : base;
        if (skin) {
            bindings[1].stride = 8 * sizeof(float);
            attributes.push_back(base[0]);
            if (cutout) attributes.push_back(base[2]);
            attributes.push_back({3,1,VK_FORMAT_R32G32B32A32_SFLOAT,0});
            attributes.push_back({4,1,VK_FORMAT_R32G32B32A32_SFLOAT,4*sizeof(float)});
            vertices.vertexBindingDescriptionCount = 2;
            vertices.vertexAttributeDescriptionCount = static_cast<std::uint32_t>(attributes.size());
            vertices.pVertexAttributeDescriptions = attributes.data();
        } else if (instanced) {
            bindings[1] = {vulkan::SpriteStream::meshBinding, sizeof(MeshInstance), VK_VERTEX_INPUT_RATE_INSTANCE};
            attributes.assign(std::begin(base), std::end(base));
            static_assert(sizeof(MeshInstance) == 7 * sizeof(float) * 4);
            for (std::uint32_t i = 0; i < 7; ++i)
                attributes.push_back({3u + i, bindings[1].binding, VK_FORMAT_R32G32B32A32_SFLOAT, 16u * i});
            vertices.vertexBindingDescriptionCount = 2;
            vertices.vertexAttributeDescriptionCount = static_cast<std::uint32_t>(attributes.size());
            vertices.pVertexAttributeDescriptions = attributes.data();
        } else if (shader && !shader->attributes.empty()) {
            attributes.reserve(std::size(base) + shader->attributes.size());
            attributes.assign(std::begin(base), std::end(base));
            constexpr VkFormat formats[]{VK_FORMAT_R32_SFLOAT, VK_FORMAT_R32G32_SFLOAT,
                                         VK_FORMAT_R32G32B32_SFLOAT, VK_FORMAT_R32G32B32A32_SFLOAT};
            for (const auto& attr : shader->attributes) {
                if (!attr.components || attr.components > 4 || attr.location != attributes.size())
                    return fail("Invalid Vulkan vertex attribute layout");
                attributes.push_back({attr.location, 1, formats[attr.components - 1], bindings[1].stride});
                bindings[1].stride += attr.components * sizeof(float);
            }
            vertices.vertexBindingDescriptionCount = 2;
            vertices.vertexAttributeDescriptionCount = static_cast<std::uint32_t>(attributes.size());
            vertices.pVertexAttributeDescriptions = attributes.data();
        }
    }
    if (indexed) {
        constexpr auto indexBinding = vulkan::SpriteStream::indexBinding;
        bindings[vertices.vertexBindingDescriptionCount++] = {indexBinding, sizeof(std::uint32_t), VK_VERTEX_INPUT_RATE_INSTANCE};
        if (sprite) attributes.assign(std::begin(spriteAttributes), std::end(spriteAttributes));
        attributes.push_back({sprite ? 4u : 10u, indexBinding, VK_FORMAT_R32_UINT, 0});
        vertices.vertexAttributeDescriptionCount = static_cast<std::uint32_t>(attributes.size());
        vertices.pVertexAttributeDescriptions = attributes.data();
    }
    VkPipelineInputAssemblyStateCreateInfo assembly{};
    assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    assembly.topology = tessellate ? VK_PRIMITIVE_TOPOLOGY_PATCH_LIST : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    const VkPipelineTessellationStateCreateInfo patch{
        VK_STRUCTURE_TYPE_PIPELINE_TESSELLATION_STATE_CREATE_INFO, nullptr, 0, 3};
    VkPipelineViewportStateCreateInfo viewport{};
    viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewport.viewportCount = viewport.scissorCount = 1;
    const VkDynamicState states[]{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR,
        VK_DYNAMIC_STATE_STENCIL_REFERENCE, VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK, VK_DYNAMIC_STATE_STENCIL_WRITE_MASK};
    const VkPipelineDynamicStateCreateInfo dynamic{
        VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, nullptr, 0,
        state.stencil == Compare::Off ? 2u : 5u, states};
    VkPipelineRasterizationStateCreateInfo raster{};
    raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    raster.polygonMode = state.wireframe ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL;
    raster.cullMode = state.cull == CullMode::Front ? VK_CULL_MODE_FRONT_BIT :
                      state.cull == CullMode::Back ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE;
    raster.frontFace = state.clockwise ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE;
    raster.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo samples{};
    samples.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    samples.rasterizationSamples = count;

    VkGraphicsPipelineCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    info.stageCount = stageCount;
    info.pStages = stages.data();
    info.pVertexInputState = &vertices;
    info.pInputAssemblyState = &assembly;
    info.pTessellationState = tessellate ? &patch : nullptr;
    info.pViewportState = &viewport;
    info.pRasterizationState = &raster;
    info.pMultisampleState = &samples;
    info.pDynamicState = &dynamic;
    info.layout = layout;
    info.renderPass = pass;
    std::array variants{info, info, info};
    std::array<VkPipelineColorBlendAttachmentState, 3> colors{};
    std::array<VkPipelineColorBlendStateCreateInfo, 3> blends{};
    std::array<VkPipelineDepthStencilStateCreateInfo, 3> depths{};
    if (pipelines.empty() || pipelines.size() > variants.size()) return fail("Invalid Vulkan pipeline batch size");
    for (std::size_t i = 0; i < pipelines.size(); ++i) {
        const auto mode = static_cast<MaterialBlend>(firstBlend + i);
        colors[i] = colorState(mode, state.colorMask);
        blends[i].sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        blends[i].attachmentCount = shadow ? 0 : 1;
        blends[i].pAttachments = &colors[i];
        variants[i].pColorBlendState = &blends[i];
        depths[i] = depthState(state, world, mode);
        variants[i].pDepthStencilState = &depths[i];
    }
    const auto size = static_cast<std::uint32_t>(pipelines.size());
    auto status = check(vkCreateGraphicsPipelines(device, cache, size, variants.data(), nullptr,
                                                  pipelines.data()), "vkCreateGraphicsPipelines");
    if (!status) {
        for (auto handle : pipelines) vkDestroyPipeline(device, handle, nullptr);
        std::ranges::fill(pipelines, VK_NULL_HANDLE);
    }
    return status;
}

}

struct Pipeline::Program {
    explicit Program(VkDevice dev) : device(dev) {}
    Program(const Program&) = delete;
    Program& operator=(const Program&) = delete;
    ~Program() {
        for (auto pipeline : pipelines) vkDestroyPipeline(device, pipeline, nullptr);
    }
    VkDevice device;
    // A scene can alternate between compact and indexed batches every
    // frame. Retain both variants only while this state is still in use.
    std::array<VkPipeline, 2> pipelines{};
    std::shared_ptr<const MaterialLayout> material;
    std::uint64_t generation{};
};

Status Pipeline::colorPass(VkDevice device, VkFormat format, VkRenderPass& pass) {
    return createPass(device, format, VK_FORMAT_UNDEFINED, VK_SAMPLE_COUNT_1_BIT, true, pass);
}

Status Pipeline::makeShadow(VkDevice device, VkPipelineCache cache, VkRenderPass pass, VkPipelineLayout layout, VkPipeline& result,
                            bool cutout, bool skin) {
    RasterState state;
    state.depth = Compare::Less;
    state.depthWrite = 1;
    if (cutout)
        return createPipelines(device, cache, VK_FORMAT_UNDEFINED, VK_SAMPLE_COUNT_1_BIT, pass, layout, shadowCutoutFragment,
                               Geometry::ShadowCutout, {&result, 1}, std::to_underlying(MaterialBlend::Opaque), nullptr, state, skin);
    return createPipelines(device, cache, VK_FORMAT_UNDEFINED, VK_SAMPLE_COUNT_1_BIT, pass, layout, shadowFragment,
                           Geometry::Shadow, {&result, 1}, std::to_underlying(MaterialBlend::Opaque), nullptr, state, skin);
}

Status Pipeline::makeLayout(VkDevice device, std::span<const VkDescriptorSetLayout> sets,
                            VkPipelineLayout& result) {
    static_assert(parameterBytes == ShaderProgram::maxPushWords * sizeof(std::uint32_t));
    const VkPushConstantRange ranges[]{
        {VK_SHADER_STAGE_VERTEX_BIT, 0, parameterOffset},
        {VK_SHADER_STAGE_FRAGMENT_BIT, parameterOffset, parameterBytes}};
    const VkPipelineLayoutCreateInfo info{
        VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0,
        static_cast<std::uint32_t>(sets.size()), sets.data(), 2, ranges};
    return createHandle(result, "vkCreatePipelineLayout", vkCreatePipelineLayout, device, &info);
}

Status Pipeline::init(VkFormat format, VkDescriptorSetLayout textures, VkFormat depth,
                      VkSampleCountFlagBits samples, bool offscreen, bool sprites) {
    format_ = format;
    stencil_ = hasStencil(depth);
    samples_ = samples;
    const VkDescriptorSetLayout sets[]{textures, textures, textures, textures};
    if (auto status = createPass(device_, format, depth, samples, offscreen, renderPass); !status) return status;
    if (auto status = makeLayout(device_, sets, layout); !status) return status;
    return sprites ? ensureSprites() : Status{};
}

Status Pipeline::ensureSprites() {
    if (sprites_.front()) return {};
    return createPipelines(device_, cache_, format_, samples_, renderPass, layout, fragmentCode, Geometry::Sprite, sprites_);
}

Status Pipeline::ensureIndexedSprites() {
    if (indexedSprites_.front()) return {};
    return createPipelines(device_, cache_, format_, samples_, renderPass, indexedLayout, indexedSpriteFragment,
                           Geometry::IndexedSprite, indexedSprites_);
}

Status Pipeline::makeEffect(VkFormat format, VkRenderPass pass, VkPipelineLayout effectLayout,
                            std::span<const std::uint32_t> code, VkPipeline& result) const {
    if (code.empty()) code = fragmentCode;
    return createPipelines(device_, cache_, format, VK_SAMPLE_COUNT_1_BIT, pass, effectLayout, code, Geometry::Effect,
                           {&result, 1}, std::to_underlying(MaterialBlend::Opaque));
}

Status Pipeline::prepare(std::span<const Quad> quads, const TextureBatch& textures, Batch& batch,
                         std::span<const DrawRange> ranges, std::span<const vulkan::DrawRun> runs) {
    batch.retained.clear();
    ++generation_;
    if (const auto table = textures.indexedLayout()) {
        if (!indexedLayout) {
            if (auto status = makeLayout(device_, {&table, 1}, indexedLayout); !status) return status;
        }
        // Direct sprite batches bypass the per-draw variant lookup.
        if (!textures.needsVariants()) {
            if (auto status = ensureIndexedSprites(); !status) return status;
        }
    }
    const Key* previous{};
    const Program* selected{};
    const DrawRange all{0, quads.size()};
    if (ranges.empty()) ranges = {&all, 1};
    DrawRange bounds{quads.size(), 0};
    for (auto [first, end] : ranges) {
        if (first > end || end > quads.size()) return fail("Invalid Vulkan pipeline range");
        if (first == end) continue;
        bounds.first = std::min(bounds.first, first);
        bounds.end = std::max(bounds.end, end);
    }
    batch.first = bounds.end ? bounds.first : 0;
    batch.draws.resize(bounds.end - batch.first);
    // DrawList groups only pipeline-compatible instances. The recorder
    // addresses a pipeline by the first quad of each run, including in
    // secondary command buffers and non-contiguous graph passes.
    if (runs.size() == quads.size()) runs = {};
    for (auto [first, end] : ranges) {
        auto run = !runs.empty() && first ? std::ranges::lower_bound(runs, first, {}, &vulkan::DrawRun::first)
                                          : runs.begin();
        while (first < end) {
            const auto i = first;
            if (runs.empty()) ++first;
            else {
                if (run == runs.end() || run->first != first || !run->count || run->count > end - first)
                    return fail("Vulkan pipeline range splits a draw run");
                first += run->count;
                ++run;
            }
            const auto& quad = quads[i];
            const auto* shader = quad.shader ? quad.shader->program : nullptr;
            if (quad.shader && !shader) return fail("Missing Vulkan material shader");
            const auto blend = std::to_underlying(quad.blend);
            const bool indexed = textures.indexed(i);
            if (builtInSprite(quad) && (indexed || sprites_[blend])) {
                if (indexed && !indexedSprites_[blend]) {
                    if (auto status = ensureIndexedSprites(); !status) return status;
                }
                batch[i] = sprite(blend, indexed);
                continue;
            }
            if (!stencil_ && quad.state.stencil != Compare::Off) return fail("Stencil attachment unavailable");
            Key key{shader ? shader->version : 0, quad.mesh != nullptr, quad.world(), quad.blend, quad.state};
            key.state.reference = key.state.readMask = key.state.writeMask = 0;
            if (!previous || *previous != key || !selected->pipelines[indexed]) {
                auto it = programs_.find(key);
                if (it == programs_.end()) {
                    auto candidate = std::make_shared<Program>(device_);
                    if (shader && shader->hasMaterialSet()) {
                        candidate->material = textures.materialLayout(shader->version);
                        if (!candidate->material) return fail("Missing Vulkan material layout");
                    }
                    it = programs_.emplace(key, std::move(candidate)).first;
                }
                auto& program = *it->second;
                auto& pipeline = program.pipelines[indexed];
                if (!pipeline) {
                    const auto geometry = indexed ? (key.mesh ? Geometry::IndexedWorldMesh : Geometry::IndexedSprite) :
                                          !key.mesh ? Geometry::Sprite : key.world ? Geometry::WorldMesh : Geometry::ScreenMesh;
                    const auto pipelineLayout = indexed ? indexedLayout : program.material ? program.material->pipeline : layout;
                    std::span<const std::uint32_t> code = fragmentCode;
                    if (shader) code = shader->spirv;
                    auto status = createPipelines(device_, cache_, format_, samples_, renderPass, pipelineLayout, code, geometry,
                                                  {&pipeline, 1}, blend, shader, key.state);
                    if (!status) {
                        programs_.erase(it);
                        return status;
                    }
                }
                if (program.generation != generation_) {
                    batch.retained.push_back(it->second);
                    program.generation = generation_;
                }
                previous = &it->first;
                selected = &program;
            }
            batch[i] = selected->pipelines[indexed];
        }
    }
    std::erase_if(programs_, [&](const auto& entry) { return entry.second->generation != generation_; });
    return {};
}

Pipeline::~Pipeline() {
    programs_.clear();
    for (auto sprite : indexedSprites_) vkDestroyPipeline(device_, sprite, nullptr);
    vkDestroyPipelineLayout(device_, indexedLayout, nullptr);
    for (auto sprite : sprites_) vkDestroyPipeline(device_, sprite, nullptr);
    vkDestroyPipelineLayout(device_, layout, nullptr);
    vkDestroyRenderPass(device_, renderPass, nullptr);
}

}
