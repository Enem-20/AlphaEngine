#include "Textures.hpp"
#include "Attachment.hpp"
#include "Pipeline.hpp"
#include "VulkanCheck.hpp"

#include <cstring>
#include <map>
#include <tuple>

namespace Alpha::Engine::Render {
namespace {

constexpr VkImageSubresourceRange colorRange{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};

constexpr auto hostMemory = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;

}

MaterialLayout::~MaterialLayout() {
    vkDestroyPipelineLayout(device, pipeline, nullptr);
    vkDestroyDescriptorSetLayout(device, descriptors, nullptr);
}

MeshBuffer::~MeshBuffer() {
    vkDestroyBuffer(device, buffer, nullptr);
    vkFreeMemory(device, memory, nullptr);
}

struct MaterialArena {
    VkDevice device;
    VkDescriptorPool pool{};
    VkBuffer buffer{};
    VkDeviceMemory allocation{};
    void* mapped{};
    VkDeviceSize capacity{};
    std::uint32_t groups{}, uniforms{}, samplers{};

    explicit MaterialArena(VkDevice dev) : device(dev) {}
    MaterialArena(const MaterialArena&) = delete;
    MaterialArena& operator=(const MaterialArena&) = delete;
    ~MaterialArena() {
        vkDestroyDescriptorPool(device, pool, nullptr);
        releaseBuffer();
    }
    void releaseBuffer() {
        if (mapped) vkUnmapMemory(device, allocation);
        vkDestroyBuffer(device, buffer, nullptr);
        vkFreeMemory(device, allocation, nullptr);
        buffer = {};
        allocation = {};
        mapped = nullptr;
        capacity = 0;
    }
    Status reserve(const VkPhysicalDeviceMemoryProperties& memory, VkDeviceSize bytes, std::uint32_t sets,
                   std::uint32_t blocks, std::uint32_t images) {
        if (!pool || sets > groups || blocks > uniforms || images > samplers) {
            vkDestroyDescriptorPool(device, pool, nullptr);
            pool = {};
            groups = std::max(groups, sets);
            uniforms = std::max(uniforms, blocks);
            samplers = std::max(samplers, images);
            VkDescriptorPoolSize sizes[2];
            std::uint32_t n{};
            if (uniforms) sizes[n++] = {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, uniforms};
            if (samplers) sizes[n++] = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, samplers};
            const VkDescriptorPoolCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
                                                  nullptr, 0, groups, n, sizes};
            auto status = createHandle(pool, "Material descriptor pool", vkCreateDescriptorPool, device, &info);
            if (!status) return status;
        } else if (auto status = check(vkResetDescriptorPool(device, pool, 0), "Reset material pool"); !status)
            return status;
        if (capacity >= bytes) return {};
        releaseBuffer();
        auto status = createBuffer(device, memory, bytes, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                                   hostMemory, buffer, allocation);
        if (!status) return status;
        void* data{};
        if (auto result = check(vkMapMemory(device, allocation, 0, bytes, 0, &data), "Map materials"); !result)
            return result;
        capacity = bytes;
        mapped = data;
        return {};
    }
};

struct SampledImage {
    VkDevice device;
    VkImage image{};
    VkDeviceMemory memory{};
    VkImageView view{};
    VkDescriptorPool pool{};
    VkDescriptorSet sets[2]{};
    bool used{};

    explicit SampledImage(VkDevice dev) : device(dev) {}
    SampledImage(const SampledImage&) = delete;
    SampledImage& operator=(const SampledImage&) = delete;
    ~SampledImage() {
        vkDestroyDescriptorPool(device, pool, nullptr);
        vkDestroyImageView(device, view, nullptr);
        vkDestroyImage(device, image, nullptr);
        vkFreeMemory(device, memory, nullptr);
    }
};

TextureBatch::~TextureBatch() {
    vkDestroyBuffer(device_, staging_, nullptr);
    vkFreeMemory(device_, memory_, nullptr);
}

void TextureBatch::upload(VkCommandBuffer command) const {
    if (!geometryCopies_.empty()) {
        for (const auto& [buffer, region] : geometryCopies_)
            vkCmdCopyBuffer(command, staging_, buffer, 1, &region);
        const VkMemoryBarrier ready{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT,
                                    VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_INDEX_READ_BIT};
        vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_VERTEX_INPUT_BIT,
                             0, 1, &ready, 0, nullptr, 0, nullptr);
    }
    for (const auto& copy : copies_) {
        VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr,
            0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, copy.image, colorRange};
        vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0, 0, nullptr, 0, nullptr, 1, &barrier);
        vkCmdCopyBufferToImage(command, staging_, copy.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                               1, &copy.region);
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT,
                             0, 0, nullptr, 0, nullptr, 1, &barrier);
    }
}

Textures::~Textures() {
    arenas_.clear();
    layouts_.clear();
    images_.clear();
    for (auto sampler : samplers_) vkDestroySampler(gpu_.device, sampler, nullptr);
    vkDestroyDescriptorSetLayout(gpu_.device, layout_, nullptr);
}

Status Textures::init() {
    vkGetPhysicalDeviceMemoryProperties(gpu_.physical, &memory_);
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(gpu_.physical, &properties);
    const auto& limits = properties.limits;
    maxSize_ = limits.maxImageDimension2D;
    maxIndex_ = limits.maxDrawIndexedIndexValue;
    const auto total = std::min({limits.maxPerStageDescriptorSamplers, limits.maxDescriptorSetSamplers,
                                 limits.maxPerStageDescriptorSampledImages, limits.maxDescriptorSetSampledImages,
                                 limits.maxPerStageResources - 2u});
    limits_ = {limits.maxUniformBufferRange / sizeof(std::uint32_t), total - 1u};
    limits_.vertexAttributes = limits.maxVertexInputAttributes;
    limits_.vertexStride = limits.maxVertexInputBindingStride;
    if (limits.maxVertexInputAttributeOffset < limits_.vertexStride)
        limits_.vertexStride = limits.maxVertexInputAttributeOffset + 1;
    limits_.geometry = gpu_.geometry;
    limits_.tessellation = gpu_.tessellation;
    limits_.wireframe = gpu_.wireframe;
    for (auto format : depthStencilFormats) {
        VkFormatProperties props{};
        vkGetPhysicalDeviceFormatProperties(gpu_.physical, format, &props);
        if (props.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) {
            limits_.stencil = true;
            break;
        }
    }
    if (gpu_.compute) {
        limits_.computeGroup = {limits.maxComputeWorkGroupSize[0], limits.maxComputeWorkGroupSize[1]};
        limits_.computeInvocations = limits.maxComputeWorkGroupInvocations;
        limits_.computeResources = limits.maxPerStageResources;
        limits_.storageBuffers = std::min(limits.maxPerStageDescriptorStorageBuffers,
                                          limits.maxDescriptorSetStorageBuffers);
        constexpr auto format = VK_FORMAT_R8G8B8A8_UNORM;
        constexpr auto features = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT |
                                  VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
        VkFormatProperties props{};
        vkGetPhysicalDeviceFormatProperties(gpu_.physical, format, &props);
        VkImageFormatProperties image{};
        auto usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT;
        if ((props.optimalTilingFeatures & features) == features &&
            vkGetPhysicalDeviceImageFormatProperties(gpu_.physical, format, VK_IMAGE_TYPE_2D,
                VK_IMAGE_TILING_OPTIMAL, usage, 0, &image) == VK_SUCCESS && (image.sampleCounts & VK_SAMPLE_COUNT_1_BIT)) {
            limits_.storageImages = std::min(limits.maxPerStageDescriptorStorageImages, limits.maxDescriptorSetStorageImages);
            limits_.compute = limits_.storageImages != 0;
        }
    }
    alignment_ = std::max<VkDeviceSize>(16, limits.minUniformBufferOffsetAlignment);
    const VkDescriptorSetLayoutBinding binding{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
                                                VK_SHADER_STAGE_ALL_GRAPHICS, nullptr};
    const VkDescriptorSetLayoutCreateInfo info{
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, 1, &binding};
    auto status = createHandle(layout_, "Create texture layout", vkCreateDescriptorSetLayout, gpu_.device, &info);
    if (!status) return status;
    for (unsigned i = 0; i < 2; ++i) {
        VkSamplerCreateInfo sampler{};
        sampler.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        sampler.magFilter = sampler.minFilter = i ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
        sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        status = createHandle(samplers_[i], "Create texture sampler", vkCreateSampler, gpu_.device, &sampler);
        if (!status) return status;
    }
    return {};
}

Status MaterialLayout::init(VkDescriptorSetLayout albedo, const ShaderProgram& shader) {
    std::vector<VkDescriptorSetLayoutBinding> bindings;
    bindings.reserve(shader.samplerCount + 1);
    if (shader.uniformWords)
        bindings.push_back({0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, VK_SHADER_STAGE_ALL_GRAPHICS, nullptr});
    for (std::uint32_t i = 0; i < shader.samplerCount; ++i)
        bindings.push_back({1 + i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_ALL_GRAPHICS, nullptr});
    const VkDescriptorSetLayoutCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0,
                                              static_cast<std::uint32_t>(bindings.size()), bindings.data()};
    auto status = createHandle(descriptors, "Material resource layout", vkCreateDescriptorSetLayout, device, &info);
    if (!status) return status;
    const VkDescriptorSetLayout sets[]{albedo, descriptors};
    return Pipeline::makeLayout(device, sets, pipeline);
}

Status Textures::create(SampledImage& image, VkExtent3D size) {
    const auto device = gpu_.device;
    const VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, nullptr, 0,
        VK_IMAGE_TYPE_2D, VK_FORMAT_R8G8B8A8_UNORM, size, 1, 1, VK_SAMPLE_COUNT_1_BIT,
        VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        VK_SHARING_MODE_EXCLUSIVE, 0, nullptr, VK_IMAGE_LAYOUT_UNDEFINED};
    auto status = createHandle(image.image, "Create texture image", vkCreateImage, device, &info);
    if (!status) return status;
    VkMemoryRequirements requirements{};
    vkGetImageMemoryRequirements(device, image.image, &requirements);
    status = allocateMemory(device, memory_, requirements, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, image.memory);
    if (!status) return status;
    status = check(vkBindImageMemory(device, image.image, image.memory, 0), "Bind texture image");
    if (!status) return status;
    const VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, nullptr, 0, image.image,
        VK_IMAGE_VIEW_TYPE_2D, info.format, {}, colorRange};
    status = createHandle(image.view, "Create texture view", vkCreateImageView, device, &view);
    if (!status) return status;

    const VkDescriptorPoolSize capacity{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2};
    const VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr,
                                           0, 2, 1, &capacity};
    status = createHandle(image.pool, "Create texture descriptors", vkCreateDescriptorPool, device, &pool);
    if (!status) return status;
    const VkDescriptorSetLayout layouts[]{layout_, layout_};
    const VkDescriptorSetAllocateInfo sets{
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, image.pool, 2, layouts};
    status = check(vkAllocateDescriptorSets(device, &sets, image.sets), "Allocate texture descriptors");
    if (!status) return status;
    VkDescriptorImageInfo bindings[2];
    VkWriteDescriptorSet writes[2];
    for (unsigned i = 0; i < 2; ++i) {
        bindings[i] = {samplers_[i], image.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, image.sets[i], 0, 0, 1,
                     VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &bindings[i], nullptr, nullptr};
    }
    vkUpdateDescriptorSets(device, 2, writes, 0, nullptr);
    return {};
}

struct Textures::MaterialPlan {
    using Key = std::tuple<std::uint64_t, VkDeviceSize, MaterialFilter, std::vector<std::uint64_t>>;
    struct Group {
        const MaterialLayout* layout;
        VkDeviceSize page, range;
        std::vector<VkDescriptorImageInfo> images;
    };
    struct Draw { std::size_t index, group; VkDeviceSize offset; };

    Key key;
    std::map<Key, std::size_t> lookup;
    std::vector<Group> groups;
    std::vector<Draw> draws;
    VkDeviceSize bytes{};
    std::uint32_t blocks{}, images{};

    Status add(Textures& owner, TextureBatch& batch, std::size_t index, const Quad& quad, auto& resolve) {
        const auto& draw = *quad.shader;
        const auto& program = *draw.program;
        const auto size = program.uniformWords * sizeof(std::uint32_t);
        auto offset = size ? bytes : 0;
        const auto stride = (size + owner.alignment_ - 1) & ~(owner.alignment_ - 1);
        if (stride > SIZE_MAX - bytes) return fail("Vulkan material buffer size overflow");
        bytes += stride;
        auto& [version, page, filter, sources] = key;
        version = program.version;
        page = offset & ~VkDeviceSize{UINT32_MAX};
        filter = quad.filter;
        sources.clear();
        for (const auto* texture : draw.textures) sources.push_back(texture->version());
        const auto [it, unique] = lookup.try_emplace(key, groups.size());
        draws.push_back({index, it->second, offset});
        if (!unique) return {};
        if (groups.size() == UINT32_MAX || sources.size() > UINT32_MAX - images)
            return fail("Too many Vulkan material descriptors in a frame");
        images += static_cast<std::uint32_t>(sources.size());
        blocks += size != 0;
        auto& layout = owner.layouts_[version];
        if (!layout) {
            auto candidate = std::make_shared<MaterialLayout>(owner.gpu_.device);
            if (auto status = candidate->init(owner.layout_, program); !status) return status;
            layout = std::move(candidate);
        }
        batch.layouts_.try_emplace(version, layout);
        auto& group = groups.emplace_back(Group{layout.get(), page, size, {}});
        group.images.reserve(sources.size());
        for (const auto* asset : draw.textures) {
            auto texture = resolve(asset);
            if (!texture) return std::unexpected(std::move(texture).error());
            group.images.push_back({owner.samplers_[filter == MaterialFilter::Nearest], (*texture)->view,
                                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
        }
        return {};
    }

    Status finish(Textures& owner, TextureBatch& batch, std::span<const Quad> quads) {
        if (groups.empty()) return {};
        for (auto& arena : owner.arenas_) {
            if (arena.use_count() == 1) {
                batch.arena_ = arena;
                break;
            }
        }
        const auto device = owner.gpu_.device;
        if (!batch.arena_)
            batch.arena_ = owner.arenas_.emplace_back(std::make_shared<MaterialArena>(device));
        auto& arena = *batch.arena_;
        const auto count = static_cast<std::uint32_t>(groups.size());
        if (auto status = arena.reserve(owner.memory_, bytes, count, blocks, images); !status) return status;
        std::vector<VkDescriptorSetLayout> layouts;
        layouts.reserve(count);
        for (const auto& group : groups) layouts.push_back(group.layout->descriptors);
        std::vector<VkDescriptorSet> sets(count);
        const VkDescriptorSetAllocateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr,
                                               arena.pool, count, layouts.data()};
        if (auto status = check(vkAllocateDescriptorSets(device, &info, sets.data()), "Material sets"); !status)
            return status;
        for (std::size_t i = 0; i < groups.size(); ++i) {
            const auto& group = groups[i];
            const VkDescriptorBufferInfo buffer{arena.buffer, group.page, group.range};
            VkWriteDescriptorSet writes[2];
            std::uint32_t n{};
            if (group.range)
                writes[n++] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, sets[i], 0, 0, 1,
                               VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, nullptr, &buffer, nullptr};
            if (!group.images.empty())
                writes[n++] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, sets[i], 1, 0,
                               static_cast<std::uint32_t>(group.images.size()),
                               VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, group.images.data(), nullptr, nullptr};
            vkUpdateDescriptorSets(device, n, writes, 0, nullptr);
        }
        batch.materials_.resize(quads.size());
        for (const auto& draw : draws) {
            const auto& group = groups[draw.group];
            if (group.range)
                std::memcpy(static_cast<std::byte*>(arena.mapped) + draw.offset,
                            quads[draw.index].shader->words.data(), group.range);
            batch.materials_[draw.index] = {group.layout->pipeline, sets[draw.group],
                                             static_cast<std::uint32_t>(draw.offset)};
        }
        return {};
    }
};

Status Textures::stage(TextureBatch& batch, VkDeviceSize bytes, std::span<const Texture* const> sources,
                       std::span<const GeometryUpload> geometry) {
    const auto device = gpu_.device;
    auto status = createBuffer(device, memory_, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                               hostMemory, batch.staging_, batch.memory_);
    if (!status) return status;
    void* mapped{};
    status = check(vkMapMemory(device, batch.memory_, 0, bytes, 0, &mapped), "Map texture staging buffer");
    if (!status) return status;
    for (std::size_t i = 0; i < sources.size(); ++i) {
        auto* out = static_cast<std::byte*>(mapped) + batch.copies_[i].region.bufferOffset;
        if (const auto* src = sources[i]) std::memcpy(out, src->pixels.data(), src->pixels.size());
        else std::memset(out, 255, 4);
    }
    for (std::size_t i = 0; i < geometry.size(); ++i) {
        auto* out = static_cast<std::byte*>(mapped) + batch.geometryCopies_[i].second.srcOffset;
        const auto& [vertices, indices] = geometry[i];
        std::memcpy(out, vertices.data(), vertices.size());
        if (!indices.empty()) std::memcpy(out + vertices.size(), indices.data(), indices.size_bytes());
    }
    vkUnmapMemory(device, batch.memory_);
    return {};
}

Result<std::shared_ptr<const TextureBatch>> Textures::prepare(std::span<const Quad> quads) {
    auto batch = std::make_shared<TextureBatch>(gpu_.device);
    batch->descriptors_.reserve(quads.size());
    batch->images_.reserve(images_.size());
    std::vector<const Texture*> sources;
    std::vector<GeometryUpload> geometry;
    MaterialPlan plan;
    VkDeviceSize bytes{};
    std::uint64_t previous{};
    SampledImage* texture = nullptr;
    const auto reject = [&](std::string reason) {
        images_.clear();
        models_.clear();
        return fail(std::move(reason));
    };
    const auto resolve = [&](const Asset<Texture>* asset) -> Result<const SampledImage*> {
        const auto version = asset ? asset->version() : 0;
        if (!texture || version != previous) {
            auto& slot = images_[version];
            if (!slot) {
                const auto* source = asset ? asset->get() : nullptr;
                const VkExtent3D size{source ? source->width : 1, source ? source->height : 1, 1};
                const auto length = VkDeviceSize(size.width) * size.height * 4;
                if (!size.width || !size.height || size.width > maxSize_ || size.height > maxSize_ ||
                    (source && length != source->pixels.size()) || length > SIZE_MAX - bytes)
                    return fail("Invalid or oversized Vulkan RGBA8 texture");
                slot = std::make_shared<SampledImage>(gpu_.device);
                if (auto status = create(*slot, size); !status)
                    return std::unexpected(std::move(status).error());
                sources.push_back(source);
                batch->copies_.push_back({slot->image,
                    {bytes, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {}, size}});
                bytes += length;
            }
            if (!slot->used) {
                batch->images_.push_back(slot);
                slot->used = true;
            }
            texture = slot.get();
            previous = version;
        }
        return texture;
    };
    const auto geometryBuffer = [&](std::uint64_t version, GeometryUpload data) -> Result<MeshBuffer*> {
        auto& slot = models_[version];
        if (!slot) {
            if (std::ranges::any_of(data.indices, [&](auto id) {
                    return id >= data.vertices.size() / sizeof(ModelVertex) || id > maxIndex_;
                }))
                return fail("Invalid Vulkan model index");
            if (data.vertices.size() > SIZE_MAX - bytes ||
                data.indices.size_bytes() > SIZE_MAX - bytes - data.vertices.size())
                return fail("Vulkan geometry size overflow");
            const auto length = data.vertices.size() + data.indices.size_bytes();
            slot = std::make_shared<MeshBuffer>(gpu_.device);
            slot->indexOffset = data.vertices.size();
            slot->indexCount = static_cast<std::uint32_t>(data.indices.size());
            constexpr auto usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
            auto status = createBuffer(gpu_.device, memory_, length, usage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                                       slot->buffer, slot->memory);
            if (!status) return std::unexpected(std::move(status).error());
            batch->geometryCopies_.emplace_back(slot->buffer, VkBufferCopy{bytes, 0, length});
            geometry.push_back(data);
            bytes += length;
        }
        batch->models_.try_emplace(version, slot);
        return slot.get();
    };
    for (std::size_t i = 0; i < quads.size(); ++i) {
        const auto& quad = quads[i];
        auto albedo = resolve(quad.texture);
        if (!albedo) return reject(std::move(albedo).error());
        const bool nearest = quad.filter == MaterialFilter::Nearest;
        batch->descriptors_.push_back((*albedo)->sets[nearest]);
        if (quad.state != RasterState{} || quad.blend > MaterialBlend::Opaque)
            batch->needsVariants_ = true;
        if (quad.state.wireframe && !limits_.wireframe) return reject("Wireframe unavailable on Vulkan device");
        if (quad.mesh) {
            batch->needsVariants_ = true;
            if (batch->meshes_.empty()) batch->meshes_.resize(quads.size());
            const auto* asset = quad.mesh->model;
            if (!asset || !*asset) return reject("Missing Vulkan model");
            const auto& model = **asset;
            if (model.vertices.empty() || model.indices.empty() || model.indices.size() % 3 ||
                model.indices.size() > UINT32_MAX || model.vertices.size() > UINT32_MAX)
                return reject("Invalid Vulkan model geometry");
            auto buffer = geometryBuffer(asset->version(), {std::as_bytes(model.vertices), model.indices});
            if (!buffer) return reject(std::move(buffer).error());
            batch->meshes_[i] = *buffer;
        }
        if (!quad.shader) continue;
        batch->needsVariants_ = true;
        const auto& draw = *quad.shader;
        if (!draw.program || draw.program->samplerCount != draw.textures.size() ||
            draw.program->wordCount != draw.words.size() || draw.program->uniformWords > draw.words.size() ||
            draw.pushConstants().size_bytes() > Pipeline::parameterBytes)
            return reject("Invalid Vulkan material parameter layout");
        if (!draw.program->geometry.spirv.empty() && !limits_.geometry)
            return reject("Geometry shaders unavailable on Vulkan device");
        if (!draw.program->hull.spirv.empty() && !limits_.tessellation)
            return reject("Tessellation unavailable on Vulkan device");
        if (!draw.program->attributes.empty()) {
            const auto* stream = quad.mesh ? quad.mesh->stream : nullptr;
            if (!stream || !stream->version || !stream->stride || stream->stride > limits_.vertexStride / sizeof(float) ||
                VkDeviceSize(stream->stride) * (*quad.mesh->model)->vertices.size() != stream->data.size() ||
                draw.program->attributes.size() + 3 > limits_.vertexAttributes ||
                !std::ranges::equal(draw.program->attributes, stream->widths, {}, &ShaderAttribute::components))
                return reject("Custom vertex stream does not match the Vulkan material shader");
            auto extra = geometryBuffer(stream->version, {std::as_bytes(std::span(stream->data)), {}});
            if (!extra) return reject(std::move(extra).error());
            if (batch->streams_.empty()) batch->streams_.resize(quads.size());
            batch->streams_[i] = (*extra)->buffer;
        }
        for (const auto* sampler : draw.textures) {
            if (!sampler || !*sampler) return reject("Missing Vulkan material sampler");
        }
        if (draw.program->extended) {
            if (draw.program->uniformWords > limits_.words || draw.textures.size() > limits_.samplers)
                return reject("Vulkan material exceeds device limits");
            if (!draw.program->hasMaterialSet()) continue;
            if (auto status = plan.add(*this, *batch, i, quad, resolve); !status)
                return reject(std::move(status).error());
            continue;
        }
        if (draw.textures.size() > std::tuple_size_v<TextureBatch::Samplers>)
            return reject("Invalid legacy Vulkan shader parameters");
        if (draw.textures.empty()) continue;
        if (batch->samplers_.empty()) batch->samplers_.resize(quads.size());
        auto& sets = batch->samplers_[i];
        for (std::size_t j = 0; j < draw.textures.size(); ++j) {
            auto image = resolve(draw.textures[j]);
            if (!image) return reject(std::move(image).error());
            sets[j] = (*image)->sets[nearest];
        }
    }
    if (auto status = plan.finish(*this, *batch, quads); !status)
        return reject(std::move(status).error());
    std::erase_if(layouts_, [&](const auto& entry) { return !batch->layouts_.contains(entry.first); });
    std::erase_if(models_, [&](const auto& entry) { return !batch->models_.contains(entry.first); });
    std::erase_if(images_, [](const auto& pair) { return !std::exchange(pair.second->used, false); });
    if (bytes) {
        if (auto status = stage(*batch, bytes, sources, geometry); !status)
            return reject(std::move(status).error());
    }
    return batch;
}

}
