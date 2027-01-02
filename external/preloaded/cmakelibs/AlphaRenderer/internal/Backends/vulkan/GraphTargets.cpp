#include "GraphTargets.hpp"
#include "Attachment.hpp"
#include "Compute.hpp"
#include "Textures.hpp"

namespace Alpha::Engine::Render {
namespace {

bool equal(VkExtent2D a, VkExtent2D b) {
    return a.width == b.width && a.height == b.height;
}

VkExtent2D outputSize(const GraphNode& node, VkExtent2D window) {
    const auto size = node.extent.size(window.width, window.height);
    return {size[0], size[1]};
}

constexpr auto sampledUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;

bool filterable(const VulkanDevice& gpu, VkFormat format) {
    VkFormatProperties props{};
    vkGetPhysicalDeviceFormatProperties(gpu.physical, format, &props);
    constexpr auto required = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
                              VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    if ((props.optimalTilingFeatures & required) != required) return false;
    VkImageFormatProperties image{};
    return vkGetPhysicalDeviceImageFormatProperties(gpu.physical, format, VK_IMAGE_TYPE_2D,
        VK_IMAGE_TILING_OPTIMAL, sampledUsage, 0, &image) == VK_SUCCESS && (image.sampleCounts & VK_SAMPLE_COUNT_1_BIT);
}

}

struct GraphTargets::Node {
    VkExtent2D extent{};
    std::unique_ptr<MaterialLayout> extra;
    std::unique_ptr<ComputePass> kernel;
};

struct GraphTargets::Image {
    struct Slot {
        Attachment color;
        VkDescriptorSet set{};
        VkBuffer buffer{};
        VkDeviceMemory memory{};
        VkDeviceSize bufferSize{};

        ComputePass::Target resource() const { return {color.image, color.view, buffer}; }
    };
    struct Pass {
        VkFramebuffer framebuffer{};
        std::array<VkDescriptorSet, 4> sets{};
        std::vector<VkDescriptorSet> textures;
        std::size_t count{};
        std::unique_ptr<ComputePass::Bindings> compute;
    };
    struct Scratch {
        VkExtent2D extent;
        VkSampleCountFlagBits samples;
        Attachment depth, multisample;
    };
    std::vector<Slot> slots;
    std::vector<Pass> passes;
    std::vector<Scratch> scratch;
};

GraphTargets::GraphTargets(const VulkanDevice& gpu, const Presentation& display, Pipeline& pipeline)
    : gpu_(gpu), display_(display), pipeline_(pipeline), programs_(gpu.device) {}

VkDeviceSize GraphTargets::targetBytes() const noexcept {
    VkDeviceSize result{};
    for (const auto& image : images_) {
        for (const auto& slot : image.slots) result += slot.color.bytes + slot.bufferSize;
        for (const auto& slot : image.scratch) result += slot.depth.bytes + slot.multisample.bytes;
    }
    return result;
}

GraphTargets::~GraphTargets() {
    const auto device = gpu_.device;
    vkDestroyDescriptorPool(device, pool_, nullptr);
    vkDestroySampler(device, sampler_, nullptr);
    for (auto& image : images_) {
        for (auto& pass : image.passes) vkDestroyFramebuffer(device, pass.framebuffer, nullptr);
        for (auto& slot : image.slots) {
            slot.color.destroy(device);
            vkDestroyBuffer(device, slot.buffer, nullptr);
            vkFreeMemory(device, slot.memory, nullptr);
        }
        for (auto& scratch : image.scratch) {
            scratch.depth.destroy(device);
            scratch.multisample.destroy(device);
        }
    }
    vkDestroyRenderPass(device, intermediate_, nullptr);
}

bool GraphTargets::adopt(const std::shared_ptr<const RenderGraph>& graph) {
    if (graph == graph_) return true;
    if (graph->hdr != graph_->hdr || graph->nodes.size() != nodes_.size() || graph->slots != graph_->slots) return false;
    for (std::size_t i = 0; i < nodes_.size(); ++i) {
        const auto& before = graph_->nodes[i];
        const auto& after = graph->nodes[i];
        if (before.kind != after.kind || before.slot != after.slot ||
            before.extent != after.extent || before.inputs != after.inputs ||
            before.inputOutputs != after.inputOutputs || before.selectiveTextures != after.selectiveTextures) return false;
        if (before.kind == GraphKind::Compute) {
            if (before.program->path != after.program->path || before.program->version != after.program->version ||
                before.extra.size() != after.extra.size()) return false;
            for (std::size_t j = 0; j < before.extra.size(); ++j)
                if (before.extra[j].slot != after.extra[j].slot) return false;
        }
        if (before.kind == GraphKind::Fullscreen && before.inputs.size() > 1 && before.program->extended != after.program->extended) return false;
    }
    graph_ = graph;
    return true;
}

Status GraphTargets::init(std::shared_ptr<const RenderGraph> graph, VkDescriptorSetLayout layout,
                          VkFormat color, VkFormat depth, VkSampleCountFlagBits samples) {
    graph_ = std::move(graph);
    layout_ = layout;
    color_ = color;
    depth_ = depth;
    samples_ = samples;
    if (!graph_->slots || graph_->nodes.empty() || graph_->nodes.back().kind != GraphKind::Fullscreen)
        return fail("Vulkan graph needs a fullscreen output");
    const auto device = gpu_.device;
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(gpu_.physical, &properties);
    const auto& limits = properties.limits;
    std::uint64_t descriptors = graph_->slots, storage = 0, buffers = 0, kernels = 0;
    nodes_.resize(graph_->nodes.size());
    std::vector<std::size_t> owners(graph_->slots, SIZE_MAX);
    std::vector<bool> bufferSlots(graph_->slots);
    for (std::size_t i = 0; i < nodes_.size(); ++i) {
        auto& node = nodes_[i];
        const auto& source = graph_->nodes[i];
        const bool last = i + 1 == nodes_.size();
        node.extent = last ? display_.extent : outputSize(source, display_.extent);
        if (!node.extent.width || node.extent.width > std::min(limits.maxImageDimension2D, limits.maxFramebufferWidth) ||
            !node.extent.height || node.extent.height > std::min(limits.maxImageDimension2D, limits.maxFramebufferHeight))
            return fail(source.name + ": target exceeds Vulkan framebuffer limits");
        if (last != (source.slot == UINT32_MAX) || (!last && source.slot >= graph_->slots))
            return fail(source.name + ": invalid output slot");
        for (std::size_t j = 0; !last && j <= source.extra.size(); ++j) {
            const auto slot = source.outputSlot(j);
            if (slot >= owners.size()) return fail(source.name + ": invalid output slot");
            auto& owner = owners[slot];
            if (owner != SIZE_MAX && (!equal(node.extent, nodes_[owner].extent) ||
                bufferSlots[slot] != source.bufferOutput(j) ||
                owner == i || (source.kind == GraphKind::Depth) != (graph_->nodes[owner].kind == GraphKind::Depth) ||
                (source.kind == GraphKind::Compute) != (graph_->nodes[owner].kind == GraphKind::Compute)))
                return fail(source.name + ": incompatible output slot");
            owner = i;
            bufferSlots[slot] = source.bufferOutput(j);
        }
        for (std::size_t j = 0; j < source.inputs.size(); ++j) {
            const auto input = source.link(j);
            if (input.node >= i || input.output > graph_->nodes[input.node].extra.size() ||
                owners[graph_->inputSlot(source, j)] != input.node ||
                bufferSlots[graph_->inputSlot(source, j)] != source.bufferInput(j))
                return fail(source.name + ": graph input has no live image");
        }

        if (source.kind == GraphKind::Compute) {
            const auto& shader = source.program;
            if (!shader || shader->computeInputs.size() != source.inputs.size() ||
                shader->computeOutputs.size() != 1 + source.extra.size()) return fail(source.name + ": invalid compute bindings");
            node.kernel = std::make_unique<ComputePass>(device, gpu_.pipelineCache.get());
            if (auto status = node.kernel->init(*shader, limits, node.extent); !status)
                return fail(source.name + ": " + status.error());
            const auto in = std::ranges::count(shader->inputBuffers, true);
            const auto out = std::ranges::count(shader->outputBuffers, true);
            descriptors += shader->computeInputs.size() - in;
            storage += shader->computeOutputs.size() - out;
            buffers += in + out;
            ++kernels;
        } else if (source.kind == GraphKind::Fullscreen) {
            const auto& shader = source.program;
            if (source.inputs.size() != 1 + (shader ? shader->samplerCount : 0) || (shader && shader->wordCount))
                return fail(source.name + ": invalid fullscreen inputs");
            if (source.inputs.size() > 1 && shader->extended) {
                node.extra = std::make_unique<MaterialLayout>(device);
                if (auto status = node.extra->init(layout_, *shader); !status) return status;
                descriptors += shader->samplerCount;
            }
        } else if (!source.selectiveTextures && source.inputs.size() > 1) {
            return fail(source.name + ": a scene can only replace albedo");
        } else if (source.kind == GraphKind::Depth && !depthPipeline_) {
            encodedDepth_ = color_;
            for (auto format : {VK_FORMAT_R32_SFLOAT, VK_FORMAT_R16_UNORM}) {
                if (!filterable(gpu_, format)) continue;
                encodedDepth_ = format;
                break;
            }
            depthPipeline_ = std::make_unique<Pipeline>(device, gpu_.pipelineCache.get());
            auto status = depthPipeline_->init(encodedDepth_, layout_, depth_, VK_SAMPLE_COUNT_1_BIT, true, false);
            if (!status) return status;
        }
    }

    if (auto status = Pipeline::colorPass(device, color_, intermediate_); !status) return status;
    if (auto status = Fullscreen::sampler(device, sampler_); !status) return status;
    const auto copies = display_.views.size();
    if (!copies || std::max({descriptors + kernels, storage, buffers}) > UINT32_MAX / copies)
        return fail("Too many graph descriptors");
    VkDescriptorPoolSize sizes[3];
    std::uint32_t sizeCount = 0;
    sizes[sizeCount++] = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, static_cast<std::uint32_t>(descriptors * copies)};
    if (storage) sizes[sizeCount++] = {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, static_cast<std::uint32_t>(storage * copies)};
    if (buffers) sizes[sizeCount++] = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, static_cast<std::uint32_t>(buffers * copies)};
    const VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0,
        static_cast<std::uint32_t>((descriptors + kernels) * copies), sizeCount, sizes};
    images_.resize(display_.views.size());
    return createHandle(pool_, "Create graph descriptors", vkCreateDescriptorPool, device, &pool);
}

Status GraphTargets::allocate(Image& image, std::size_t i) {
    const auto& node = graph_->nodes[i];
    const auto size = nodes_[i].extent;
    const auto device = gpu_.device;
    const bool depth = node.kind == GraphKind::Depth;
    const bool last = node.slot == UINT32_MAX;
    auto& pass = image.passes[i];
    const auto input = [&](std::size_t index) -> const Image::Slot& {
        return image.slots[graph_->inputSlot(node, index)];
    };
    if (const auto& kernel = nodes_[i].kernel) {
        std::vector<ComputePass::Target> inputs;
        for (std::size_t j = 0; j < node.inputs.size(); ++j) inputs.push_back(input(j).resource());
        std::vector<ComputePass::Target> outputs;
        for (std::size_t j = 0; j <= node.extra.size(); ++j) {
            auto& slot = image.slots[node.outputSlot(j)];
            if (node.bufferOutput(j)) {
                if (!slot.buffer) {
                    VkPhysicalDeviceMemoryProperties memory{};
                    vkGetPhysicalDeviceMemoryProperties(gpu_.physical, &memory);
                    const auto bytes = VkDeviceSize(size.width) * size.height * 4 * sizeof(float);
                    auto status = createBuffer(device, memory, bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                               VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, slot.buffer, slot.memory);
                    if (!status) return status;
                    slot.bufferSize = bytes;
                }
            } else if (!slot.color.image) {
                constexpr auto usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
                auto status = slot.color.create(gpu_, size, VK_FORMAT_R8G8B8A8_UNORM,
                                                VK_SAMPLE_COUNT_1_BIT, usage, VK_IMAGE_ASPECT_COLOR_BIT);
                if (!status) return status;
                status = Fullscreen::bind(device, pool_, layout_, sampler_, {&slot.color.view, 1}, 0, slot.set);
                if (!status) return status;
            }
            outputs.push_back(slot.resource());
        }
        pass.compute = std::make_unique<ComputePass::Bindings>();
        return kernel->bind(*pass.compute, pool_, sampler_, inputs, outputs);
    }
    VkImageView output{};
    if (!last) {
        auto& slot = image.slots[node.slot];
        if (!slot.color.image) {
            auto status = slot.color.create(gpu_, size, depth ? encodedDepth_ : color_,
                                            VK_SAMPLE_COUNT_1_BIT, sampledUsage, VK_IMAGE_ASPECT_COLOR_BIT);
            if (!status) return status;
            status = Fullscreen::bind(device, pool_, layout_, sampler_, {&slot.color.view, 1}, 0, slot.set);
            if (!status) return status;
        }
        output = slot.color.view;
    }

    if (node.selectiveTextures) {
        pass.textures.resize(node.inputs.size());
        for (std::size_t j = 0; j < node.inputs.size(); ++j) pass.textures[j] = input(j).set;
    } else if (!node.inputs.empty()) pass.sets[pass.count++] = input(0).set;
    if (node.kind == GraphKind::Fullscreen) {
        if (auto& extra = nodes_[i].extra) {
            std::vector<VkImageView> views;
            for (std::size_t j = 1; j < node.inputs.size(); ++j) views.push_back(input(j).color.view);
            auto status = Fullscreen::bind(device, pool_, extra->descriptors, sampler_, views, 1, pass.sets[pass.count++]);
            if (!status) return status;
        } else {
            if (node.inputs.size() > pass.sets.size()) return fail(node.name + ": too many legacy sampler sets");
            for (std::size_t j = 1; j < node.inputs.size(); ++j) pass.sets[pass.count++] = input(j).set;
        }
        if (last) return {};
        return Fullscreen::framebuffer(device, intermediate_, size, output, pass.framebuffer);
    }

    const auto samples = depth ? VK_SAMPLE_COUNT_1_BIT : samples_;
    const bool resolve = samples != VK_SAMPLE_COUNT_1_BIT;
    auto found = std::ranges::find_if(image.scratch, [&](const auto& item) {
        return item.samples == samples && equal(item.extent, size);
    });
    if (found == image.scratch.end()) {
        auto& scratch = image.scratch.emplace_back(size, samples);
        auto status = scratch.depth.create(gpu_, size, depth_, samples, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
                                           VK_IMAGE_ASPECT_DEPTH_BIT);
        if (!status) return status;
        if (resolve) {
            status = scratch.multisample.create(gpu_, size, color_, samples, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
                                                 VK_IMAGE_ASPECT_COLOR_BIT);
            if (!status) return status;
        }
        found = std::prev(image.scratch.end());
    }
    const VkImageView attachments[]{resolve ? found->multisample.view : output, found->depth.view, output};
    const auto renderPass = depth ? depthPipeline_->renderPass : pipeline_.renderPass;
    const VkFramebufferCreateInfo create{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, nullptr, 0, renderPass,
        resolve ? 3u : 2u, attachments, size.width, size.height, 1};
    return createHandle(pass.framebuffer, "Create graph framebuffer", vkCreateFramebuffer, device, &create);
}

Status GraphTargets::begin(std::size_t image, const std::array<float, 4>& background) {
    image_ = image;
    programs_.begin(background);
    auto& target = images_[image];
    if (!target.passes.empty()) return {};
    target.slots.resize(graph_->slots);
    target.passes.resize(nodes_.size());
    for (std::size_t i = 0; i < nodes_.size(); ++i) {
        if (auto status = allocate(target, i); !status) return fail(graph_->nodes[i].name + ": " + status.error());
    }
    return {};
}

GraphTargets::View GraphTargets::scene(std::size_t node) const {
    const auto& pass = images_[image_].passes[node];
    return {nodes_[node].extent, pass.framebuffer, pass.sets[0], pass.textures};
}

void GraphTargets::dispatch(VkCommandBuffer command, std::size_t i) const {
    nodes_[i].kernel->record(command, *images_[image_].passes[i].compute, graph_->nodes[i].params);
}

Status GraphTargets::fullscreen(VkCommandBuffer command, std::size_t i, Fullscreen::Batch& retained,
                                const Fullscreen::Final& final) {
    const auto& node = graph_->nodes[i];
    const auto& pass = images_[image_].passes[i];
    const bool last = node.slot == UINT32_MAX;
    const auto output = last ? final.target : Fullscreen::Output{
        intermediate_, color_, pass.framebuffer, nodes_[i].extent, false};
    const auto layout = nodes_[i].extra ? nodes_[i].extra->pipeline : pipeline_.layout;
    return programs_.draw(command, pipeline_, node.program, node.params, output, layout,
                          {pass.sets.data(), pass.count}, retained, final.overlay);
}

}
