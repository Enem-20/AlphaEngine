#pragma once

#include "GraphTargets.hpp"
#include "Textures.hpp"
#include "VulkanCheck.hpp"

namespace Alpha::Engine::Render {

inline Status recordBatch(VkCommandBuffer cmd, const Pipeline& pipeline, GraphTargets::View target,
                          VkExtent2D window, std::span<const Quad> quads, const TextureBatch& textures,
                          const Pipeline::Batch& programs, std::size_t first) {
    VkCommandBufferInheritanceInfo inheritance{};
    inheritance.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_INFO;
    inheritance.renderPass = pipeline.renderPass;
    inheritance.framebuffer = target.framebuffer;
    const VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr,
        VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT | VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT,
        &inheritance};
    if (auto status = check(vkBeginCommandBuffer(cmd, &begin), "Begin secondary command buffer"); !status)
        return status;
    const auto extent = target.extent;
    const VkViewport viewport{0, 0, static_cast<float>(extent.width), static_cast<float>(extent.height), 0, 1};
    const VkRect2D rect{{0, 0}, extent};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &rect);
    VkPipeline previousPipeline{};
    VkDescriptorSet previousSet{};
    VkBuffer previousModel{};
    VkBuffer previousStream{};
    const RasterState* stencil{};
    bool needsScale = true;
    TextureBatch::Samplers previousSamplers{};
    const auto descriptors = textures.descriptors().subspan(first, quads.size());
    const float width = static_cast<float>(window.width), height = static_cast<float>(window.height);
    const float scale[]{2.f / width, 2.f / height};
    for (std::size_t i = 0; i < quads.size(); ++i) {
        const auto& quad = quads[i];
        const auto variant = programs.draws.empty() ? pipeline.sprite(std::to_underlying(quad.blend))
                                                    : programs.draws[first + i];
        if (previousPipeline != variant) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, variant);
            previousPipeline = variant;
            stencil = nullptr;
        }
        if (quad.state.stencil != Compare::Off) {
            const auto& state = quad.state;
            if (!stencil || stencil->reference != state.reference)
                vkCmdSetStencilReference(cmd, VK_STENCIL_FACE_FRONT_AND_BACK, state.reference);
            if (!stencil || stencil->readMask != state.readMask)
                vkCmdSetStencilCompareMask(cmd, VK_STENCIL_FACE_FRONT_AND_BACK, state.readMask);
            if (!stencil || stencil->writeMask != state.writeMask)
                vkCmdSetStencilWriteMask(cmd, VK_STENCIL_FACE_FRONT_AND_BACK, state.writeMask);
            stencil = &state;
        }
        const auto albedo = target.albedo ? target.albedo : descriptors[i];
        if (previousSet != albedo) {
            previousSet = albedo;
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.layout,
                                    0, 1, &previousSet, 0, nullptr);
        }
        if (const auto* shader = quad.shader) {
            if (shader->program->hasMaterialSet()) {
                const auto& material = textures.material(first + i);
                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, material.pipeline,
                                        1, 1, &material.set, shader->program->uniformWords ? 1u : 0u,
                                        &material.offset);
                previousSamplers = {};
            } else if (!shader->textures.empty()) {
                const auto& sets = textures.samplers(first + i);
                if (previousSamplers != sets) {
                    const auto count = static_cast<std::uint32_t>(shader->textures.size());
                    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.layout,
                                            1, count, sets.data(), 0, nullptr);
                    previousSamplers = sets;
                }
            }
            if (const auto push = shader->pushConstants(); !push.empty())
                vkCmdPushConstants(cmd, pipeline.layout, VK_SHADER_STAGE_FRAGMENT_BIT,
                                   Pipeline::parameterOffset, static_cast<std::uint32_t>(push.size_bytes()),
                                   push.data());
        }
        if (quad.mesh) {
            const auto& model = textures.mesh(first + i);
            if (model.buffer != previousModel) {
                constexpr VkDeviceSize zero = 0;
                vkCmdBindVertexBuffers(cmd, 0, 1, &model.buffer, &zero);
                vkCmdBindIndexBuffer(cmd, model.buffer, model.indexOffset, VK_INDEX_TYPE_UINT32);
                previousModel = model.buffer;
            }
            if (auto stream = textures.stream(first + i); stream && previousStream != stream) {
                constexpr VkDeviceSize zero = 0;
                previousStream = stream;
                vkCmdBindVertexBuffers(cmd, 1, 1, &previousStream, &zero);
            }
            const auto values = quad.world() ? meshConstants(quad, viewport.width, viewport.height)
                                             : meshConstants(quad, width, height);
            static_assert(sizeof(values) == Pipeline::parameterOffset);
            vkCmdPushConstants(cmd, pipeline.layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(values), &values);
            vkCmdDrawIndexed(cmd, model.indexCount, 1, 0, 0, 0);
            needsScale = true;
        } else {
            if (needsScale) {
                vkCmdPushConstants(cmd, pipeline.layout, VK_SHADER_STAGE_VERTEX_BIT, 64, sizeof(scale), scale);
                needsScale = false;
            }
            struct { std::array<float, 8> xy; std::array<float, 4> color, uv; } values{quad.xy, quad.color, quad.uv};
            if (quad.triangle) {
                const auto a = quad.texCoord(0), b = quad.texCoord(1), c = quad.texCoord(2);
                values.uv = {a[0], a[1], b[0], b[1]};
                values.xy[6] = c[0];
                values.xy[7] = c[1];
            }
            static_assert(sizeof(values) == 64);
            vkCmdPushConstants(cmd, pipeline.layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(values), &values);
            vkCmdDraw(cmd, quad.triangle ? 3 : 6, 1, 0, quad.triangle ? 1 : 0);
        }
    }
    return check(vkEndCommandBuffer(cmd), "End secondary command buffer");
}

}
