#include "PostProcess.hpp"
#include "Attachment.hpp"
#include <cmath>

namespace Alpha::Engine::Render {

VkClearValue clearColor(VkFormat format, const std::array<float, 4>& background) {
    auto channels = background;
    if (isSrgb(format)) {
        for (std::size_t i = 0; i < 3; ++i) {
            auto& x = channels[i];
            x = x <= 0.04045f ? x / 12.92f : std::pow((x + 0.055f) / 1.055f, 2.4f);
        }
    }
    VkClearValue value{};
    std::ranges::copy(channels, value.color.float32);
    return value;
}

Status Fullscreen::framebuffer(VkDevice device, VkRenderPass pass, VkExtent2D extent, VkImageView view, VkFramebuffer& target) {
    const VkFramebufferCreateInfo create{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, nullptr, 0,
        pass, 1, &view, extent.width, extent.height, 1};
    return createHandle(target, "Create post-process framebuffer", vkCreateFramebuffer, device, &create);
}

struct PostProcess::Target {
    struct Image {
        Attachment attachment;
        VkFramebuffer framebuffer{};
        VkDescriptorSet input{};
    };
    std::array<Image, 2> images{};
};

struct Fullscreen::Effect {
    VkDevice device;
    VkPipeline intermediate{}, final{}, masked{};
    std::uint64_t generation{};

    explicit Effect(VkDevice device) : device(device) {}
    ~Effect() {
        vkDestroyPipeline(device, intermediate, nullptr);
        vkDestroyPipeline(device, final, nullptr);
        vkDestroyPipeline(device, masked, nullptr);
    }
    Effect(const Effect&) = delete;
    Effect& operator=(const Effect&) = delete;
};

PostProcess::PostProcess(const VulkanDevice& gpu, const Presentation& display)
    : gpu_(gpu), display_(display), programs_(gpu.device) {}

VkDeviceSize PostProcess::targetBytes() const noexcept {
    VkDeviceSize result{};
    for (const auto& target : targets_)
        for (const auto& image : target.images) result += image.attachment.bytes;
    return result;
}

PostProcess::~PostProcess() {
    const auto device = gpu_.device;
    vkDestroyDescriptorPool(device, pool_, nullptr);
    vkDestroySampler(device, sampler_, nullptr);
    for (auto& target : targets_) {
        for (auto& image : target.images) {
            vkDestroyFramebuffer(device, image.framebuffer, nullptr);
            image.attachment.destroy(device);
        }
    }
    vkDestroyRenderPass(device, intermediate_, nullptr);
}

Status PostProcess::init(VkFormat color, VkDescriptorSetLayout textures) {
    format_ = color;
    layout_ = textures;
    const auto device = gpu_.device;
    if (auto status = Pipeline::colorPass(device, format_, intermediate_); !status) return status;
    if (auto status = Fullscreen::sampler(device, sampler_); !status) return status;
    const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                    static_cast<std::uint32_t>(2 * display_.views.size())};
    const VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0,
                                          size.descriptorCount, 1, &size};
    if (auto status = createHandle(pool_, "Create frame descriptors", vkCreateDescriptorPool, device, &pool); !status)
        return status;
    targets_.resize(display_.views.size());
    for (auto& target : targets_)
        if (auto status = addImage(target, 0); !status) return status;
    return {};
}

Status PostProcess::addImage(Target& target, std::size_t index) {
    auto& image = target.images[index];
    constexpr auto usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    auto status = image.attachment.create(gpu_, display_.extent, format_, VK_SAMPLE_COUNT_1_BIT,
                                          usage, VK_IMAGE_ASPECT_COLOR_BIT);
    if (!status) return status;
    const auto device = gpu_.device;
    status = Fullscreen::bind(device, pool_, layout_, sampler_, {&image.attachment.view, 1}, 0, image.input);
    if (!status) return status;
    return Fullscreen::framebuffer(device, intermediate_, display_.extent, image.attachment.view, image.framebuffer);
}

VkImageView PostProcess::sceneView(std::size_t index) const noexcept {
    return targets_[index].images[0].attachment.view;
}

Status PostProcess::record(VkCommandBuffer cmd, const Pipeline& scene, std::size_t index,
                           const FrameStyle& style, Fullscreen::Batch& retained, const Fullscreen::Final& final) {
    auto& target = targets_[index];
    const auto& effects = style.effects;
    if (effects.size() > 1 && !target.images[1].attachment.image) {
        if (auto status = addImage(target, 1); !status) return status;
    }

    programs_.begin(style.background);
    for (std::size_t i = 0; i < effects.size(); ++i) {
        const auto& effect = effects[i];
        if (!effect.program || !effect.program->fields.empty())
            return fail("Vulkan post effects require a shader without material parameters");
        const bool last = i + 1 == effects.size();
        const auto output = last ? final.target : Fullscreen::Output{
            intermediate_, format_, target.images[(i + 1) % 2].framebuffer, display_.extent, false};
        auto status = programs_.draw(cmd, scene, effect.program, effect.params, output, scene.layout,
                                     {&target.images[i % 2].input, 1}, retained, final.overlay);
        if (!status) return status;
    }
    programs_.finish();
    return {};
}

Status Fullscreen::sampler(VkDevice device, VkSampler& result) {
    VkSamplerCreateInfo sampler{};
    sampler.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sampler.magFilter = sampler.minFilter = VK_FILTER_LINEAR;
    sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    return createHandle(result, "Create frame sampler", vkCreateSampler, device, &sampler);
}

Status Fullscreen::bind(VkDevice device, VkDescriptorPool pool, VkDescriptorSetLayout layout, VkSampler sampler,
                        std::span<const VkImageView> views, std::uint32_t first, VkDescriptorSet& set) {
    const VkDescriptorSetAllocateInfo allocation{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, pool, 1, &layout};
    auto status = check(vkAllocateDescriptorSets(device, &allocation, &set), "Allocate frame descriptor");
    if (!status) return status;
    for (VkImageView view : views) {
        const VkDescriptorImageInfo info{sampler, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, first++, 0, 1,
                                         VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &info, nullptr, nullptr};
        vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
    }
    return {};
}

Status Fullscreen::draw(VkCommandBuffer cmd, const Pipeline& scene, const ProgramPtr& shader,
                        const std::array<float, 4>& params, const Output& output, VkPipelineLayout layout,
                        std::span<const VkDescriptorSet> sets, Batch& retained, Overlay overlay) {
    auto& slot = programs_[shader ? shader->version : 0];
    if (!slot) slot = std::make_shared<Effect>(device_);
    auto& pipeline = output.depth ? slot->masked : output.present ? slot->final : slot->intermediate;
    if (!pipeline) {
        std::span<const std::uint32_t> code;
        if (shader) code = shader->spirv;
        if (auto status = scene.makeEffect(output.format, output.pass, layout, code, pipeline); !status)
            return fail("Post effect " + (shader ? shader->path : std::string("copy")) + ": " + status.error());
    }
    if (slot->generation != generation_) {
        retained.push_back(slot);
        slot->generation = generation_;
    }
    const auto size = output.extent;
    const VkViewport viewport{0, 0, static_cast<float>(size.width), static_cast<float>(size.height), 0, 1};
    const VkRect2D rect{{0, 0}, size};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &rect);
    struct {
        std::array<float, 8> xy{0, 0, 1, 0, 1, 1, 0, 1};
        std::array<float, 4> tint{1, 1, 1, 1};
        std::array<float, 4> uv{0, 0, 1, 1};
        std::array<float, 2> pixelToNdc{2, 2};
    } values;
    static_assert(sizeof(values) == 72);
    if (shader) values.tint = params;
    VkClearValue clear[]{clearColor(output.format, background_), {}};
    clear[1].depthStencil = {1.f, 0};
    const VkRenderPassBeginInfo begin{
        VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, nullptr, output.pass, output.framebuffer, rect,
        output.depth ? 2u : 1u, clear};
    vkCmdBeginRenderPass(cmd, &begin, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0,
                            static_cast<std::uint32_t>(sets.size()), sets.data(), 0, nullptr);
    vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(values), &values);
    vkCmdDraw(cmd, 6, 1, 0, 0);
    if (output.present) overlay(cmd, size);
    vkCmdEndRenderPass(cmd);
    return {};
}

void Fullscreen::finish() {
    std::erase_if(programs_, [&](const auto& entry) { return entry.second->generation != generation_; });
}

}
