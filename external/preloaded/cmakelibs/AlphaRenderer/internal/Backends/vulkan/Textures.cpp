#include "Textures.hpp"
#include "MemoryBudget.hpp"
#include "MappedBuffer.hpp"
#include "Attachment.hpp"
#include "Pipeline.hpp"
#include "VulkanCheck.hpp"

#include <chrono>
#include <cstring>
#include <map>
#include <tuple>

namespace Alpha::Engine::Render {
namespace {

constexpr VkImageSubresourceRange colorRange{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};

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
    struct Binding {
        std::shared_ptr<const MaterialLayout> layout;
        VkDeviceSize page, range;
    };
    VkDevice device;
    VkDescriptorPool pool{};
    vulkan::MappedBuffer uniforms;
    std::vector<VkDescriptorSet> sets;
    std::vector<Binding> bindings;
    std::uint32_t maxGroups{}, maxBlocks{}, maxImages{};

    explicit MaterialArena(VkDevice dev) : device(dev), uniforms(dev) {}
    MaterialArena(const MaterialArena&) = delete;
    MaterialArena& operator=(const MaterialArena&) = delete;
    ~MaterialArena() { vkDestroyDescriptorPool(device, pool, nullptr); }

    Status allocate(const auto& groups, std::uint32_t blocks, std::uint32_t images) {
        const auto count = static_cast<std::uint32_t>(groups.size());
        bool same = bindings.size() == count;
        for (std::size_t i = 0; same && i < count; ++i)
            same = bindings[i].layout == groups[i].layout;
        if (same) return {};

        bindings.clear();
        if (!pool || count > maxGroups || blocks > maxBlocks || images > maxImages) {
            vkDestroyDescriptorPool(device, pool, nullptr);
            pool = {};
            maxGroups = std::max(maxGroups, count);
            maxBlocks = std::max(maxBlocks, blocks);
            maxImages = std::max(maxImages, images);
            VkDescriptorPoolSize sizes[2];
            std::uint32_t n{};
            if (maxBlocks) sizes[n++] = {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, maxBlocks};
            if (maxImages) sizes[n++] = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, maxImages};
            const VkDescriptorPoolCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
                                                  nullptr, 0, maxGroups, n, sizes};
            auto status = createHandle(pool, "Material descriptor pool", vkCreateDescriptorPool, device, &info);
            if (!status) return status;
        } else if (auto status = check(vkResetDescriptorPool(device, pool, 0), "Reset material pool"); !status)
            return status;

        std::vector<VkDescriptorSetLayout> layouts;
        layouts.reserve(count);
        for (const auto& group : groups) layouts.push_back(group.layout->descriptors);
        sets.resize(count);
        const VkDescriptorSetAllocateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr,
                                               pool, count, layouts.data()};
        return check(vkAllocateDescriptorSets(device, &info, sets.data()), "Material sets");
    }

    Status prepare(const VkPhysicalDeviceMemoryProperties& memory, VkDeviceSize bytes, const auto& groups,
                   std::uint32_t blocks, std::uint32_t images) {
        if (auto status = allocate(groups, blocks, images); !status) return status;
        const bool rebind = bindings.empty() || bytes > uniforms.capacity();
        if (auto status = uniforms.reserve(memory, bytes, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT); !status) return status;
        bindings.resize(groups.size());
        for (std::size_t i = 0; i < groups.size(); ++i) {
            const auto& group = groups[i];
            auto& last = bindings[i];
            const VkDescriptorBufferInfo buffer{uniforms.buffer(), group.page, group.range};
            VkWriteDescriptorSet writes[2];
            std::uint32_t n{};
            if (group.range && (rebind || group.page != last.page || group.range != last.range))
                writes[n++] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, sets[i], 0, 0, 1,
                               VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, nullptr, &buffer, nullptr};
            if (!group.images.empty())
                writes[n++] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, sets[i], 1, 0,
                               static_cast<std::uint32_t>(group.images.size()),
                               VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, group.images.data(), nullptr, nullptr};
            if (n) vkUpdateDescriptorSets(device, n, writes, 0, nullptr);
            last = {group.layout, group.page, group.range};
        }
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
    VkExtent3D extent{};
    VkDeviceSize bytes{};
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

GpuMemory Textures::memory() const noexcept {
    GpuMemory result;
    vulkan::readMemoryBudget(result, gpu_, memory_);
    result.targets = shadows_.bytes();
    result.cachedTextures = recycled_.bytes();
    for (const auto& [_, image] : images_) result.textures += image->bytes;
    for (const auto& [_, mesh] : models_)
        result.meshes += mesh->indexOffset + sizeof(std::uint32_t) * mesh->indexCount;
    return result;
}

void TextureBatch::upload(VkCommandBuffer command) const {
    if (!geometryCopies_.empty()) {
        for (const auto& [buffer, region] : geometryCopies_)
            vkCmdCopyBuffer(command, staging_->buffer(), buffer, 1, &region);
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
        vkCmdCopyBufferToImage(command, staging_->buffer(), copy.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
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
    recycled_.clear();
    uploads_.clear();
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

struct Textures::UploadPlan {
    struct GeometryUpload {
        std::span<const std::byte> vertices;
        std::span<const std::uint32_t> indices;
    };
    std::vector<const Texture*> sources;
    std::vector<GeometryUpload> geometry;
    VkDeviceSize bytes{};

    Status stage(TextureBatch& batch, VkDevice device, const VkPhysicalDeviceMemoryProperties& memory,
                 vulkan::ReusePool<vulkan::MappedBuffer>& pool) const {
        if (!bytes) return {};
        batch.staging_ = pool.take([&](const auto& buffer) { return buffer.fits(bytes); });
        if (!batch.staging_) {
            batch.staging_ = std::make_shared<vulkan::MappedBuffer>(device);
            if (auto status = batch.staging_->reserve(memory, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT); !status)
                return status;
        }
        pool.retain(batch.staging_, batch.staging_->capacity());
        auto* mapped = batch.staging_->data();
        for (std::size_t i = 0; i < sources.size(); ++i) {
            auto* out = mapped + batch.copies_[i].region.bufferOffset;
            if (const auto* src = sources[i]) std::memcpy(out, src->pixels.data(), src->pixels.size());
            else std::memset(out, 255, 4);
        }
        for (std::size_t i = 0; i < geometry.size(); ++i) {
            auto* out = mapped + batch.geometryCopies_[i].second.srcOffset;
            const auto& [vertices, indices] = geometry[i];
            std::memcpy(out, vertices.data(), vertices.size());
            if (!indices.empty()) std::memcpy(out + vertices.size(), indices.data(), indices.size_bytes());
        }
        return {};
    }
};

struct Textures::ImagePlan {
    TextureBatch& batch;
    UploadPlan& upload;
    VkDevice device;
    const VkPhysicalDeviceMemoryProperties& memory_;
    const VkSampler* samplers_;
    VkDescriptorSetLayout layout_;
    std::uint32_t maxSize_;
    decltype(Textures::images_)& images_;
    decltype(Textures::recycled_)& recycled_;
    std::uint64_t previous{};
    SampledImage* texture{};

    Status create(SampledImage& image, VkExtent3D size) const {
        const VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, nullptr, 0,
            VK_IMAGE_TYPE_2D, VK_FORMAT_R8G8B8A8_UNORM, size, 1, 1, VK_SAMPLE_COUNT_1_BIT,
            VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
            VK_SHARING_MODE_EXCLUSIVE, 0, nullptr, VK_IMAGE_LAYOUT_UNDEFINED};
        auto status = createHandle(image.image, "Create texture image", vkCreateImage, device, &info);
        if (!status) return status;
        VkMemoryRequirements requirements{};
        vkGetImageMemoryRequirements(device, image.image, &requirements);
        image.extent = size;
        image.bytes = requirements.size;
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

    Result<const SampledImage*> operator()(const Asset<Texture>* asset) {
        const auto version = asset ? asset->version() : 0;
        if (texture && version == previous) return texture;
        return resolve(asset, version);
    }

    Result<const SampledImage*> resolve(const Asset<Texture>* asset, std::uint64_t version) {
        auto& slot = images_[version];
        if (!slot) {
            const auto* source = asset ? asset->get() : nullptr;
            const VkExtent3D size{source ? source->width : 1, source ? source->height : 1, 1};
            const auto length = VkDeviceSize(size.width) * size.height * 4;
            if (!size.width || !size.height || size.width > maxSize_ || size.height > maxSize_ ||
                (source && length != source->pixels.size()) || length > SIZE_MAX - upload.bytes)
                return fail("Invalid or oversized Vulkan RGBA8 texture");
            slot = recycled_.take([&](const SampledImage& candidate) {
                return candidate.extent.width == size.width && candidate.extent.height == size.height;
            });
            if (!slot) {
                slot = std::make_shared<SampledImage>(device);
                if (auto status = create(*slot, size); !status)
                    return std::unexpected(std::move(status).error());
            }
            upload.sources.push_back(source);
            batch.copies_.push_back({slot->image,
                {upload.bytes, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {}, size}});
            upload.bytes += length;
        }
        if (!slot->used) {
            batch.images_.push_back(slot);
            slot->used = true;
        }
        texture = slot.get();
        previous = version;
        return texture;
    }

    Status bind(const Quad& quad) {
        auto albedo = (*this)(quad.texture);
        if (!albedo) return std::unexpected(std::move(albedo).error());
        batch.descriptors_.push_back((*albedo)->sets[quad.filter == MaterialFilter::Nearest]);
        return {};
    }

    void finish() {
        std::erase_if(images_, [&](const auto& pair) {
            if (std::exchange(pair.second->used, false)) return false;
            recycled_.retain(pair.second, pair.second->bytes);
            return true;
        });
    }
};

struct Textures::GeometryPlan {
    TextureBatch& batch;
    UploadPlan& upload;
    VkDevice device;
    const VkPhysicalDeviceMemoryProperties& memory_;
    const ShaderLimits& limits_;
    std::uint32_t maxIndex_;
    decltype(Textures::models_)& models_;

    Result<MeshBuffer*> geometryBuffer(std::uint64_t version, UploadPlan::GeometryUpload data) {
        auto& slot = models_[version];
        if (!slot) {
            if (std::ranges::any_of(data.indices, [&](auto id) {
                    return id >= data.vertices.size() / sizeof(ModelVertex) || id > maxIndex_;
                }))
                return fail("Invalid Vulkan model index");
            if (data.vertices.size() > SIZE_MAX - upload.bytes ||
                data.indices.size_bytes() > SIZE_MAX - upload.bytes - data.vertices.size())
                return fail("Vulkan geometry size overflow");
            const auto length = data.vertices.size() + data.indices.size_bytes();
            slot = std::make_shared<MeshBuffer>(device);
            slot->indexOffset = data.vertices.size();
            slot->indexCount = static_cast<std::uint32_t>(data.indices.size());
            constexpr auto usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
            auto status = createBuffer(device, memory_, length, usage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                                       slot->buffer, slot->memory);
            if (!status) return std::unexpected(std::move(status).error());
            batch.geometryCopies_.emplace_back(slot->buffer, VkBufferCopy{upload.bytes, 0, length});
            upload.geometry.push_back(data);
            upload.bytes += length;
        }
        batch.models_.try_emplace(version, slot);
        return slot.get();
    }

    Result<MeshBuffer*> modelBuffer(const Asset<Model>& asset) {
        if (!asset) return fail("Missing Vulkan model");
        const auto& model = *asset;
        if (model.vertices.empty() || model.indices.empty() || model.indices.size() % 3 ||
            model.indices.size() > UINT32_MAX || model.vertices.size() > UINT32_MAX)
            return fail("Invalid Vulkan model geometry");
        return geometryBuffer(asset.version(), {std::as_bytes(model.vertices), model.indices});
    }

    Status bind(const Quad& quad, std::size_t i, std::size_t count) {
        if (quad.mesh) {
            if (batch.meshes_.empty()) batch.meshes_.resize(count);
            const auto* asset = quad.mesh->model;
            if (!asset) return fail("Missing Vulkan model");
            auto buffer = modelBuffer(*asset);
            if (!buffer) return std::unexpected(std::move(buffer).error());
            batch.meshes_[i] = *buffer;
        }
        if (!quad.shader) return {};
        const auto& draw = *quad.shader;
        if (!draw.program->attributes.empty()) {
            const auto* stream = quad.mesh ? quad.mesh->stream : nullptr;
            if (!stream || !stream->version || !stream->stride || stream->stride > limits_.vertexStride / sizeof(float) ||
                VkDeviceSize(stream->stride) * (*quad.mesh->model)->vertices.size() != stream->data.size() ||
                draw.program->attributes.size() + 3 > limits_.vertexAttributes ||
                !std::ranges::equal(draw.program->attributes, stream->widths, {}, &ShaderAttribute::components))
                return fail("Custom vertex stream does not match the Vulkan material shader");
            auto extra = geometryBuffer(stream->version, {std::as_bytes(std::span(stream->data)), {}});
            if (!extra) return fail(std::move(extra).error());
            if (batch.streams_.empty()) batch.streams_.resize(count);
            batch.streams_[i] = (*extra)->buffer;
        }
        return {};
    }

    void finish() {
        std::erase_if(models_, [&](const auto& entry) { return !batch.models_.contains(entry.first); });
    }
};

struct Textures::MaterialPlan {
    VkDevice device;
    const VkPhysicalDeviceMemoryProperties& memory;
    VkDescriptorSetLayout layoutHandle;
    VkDeviceSize alignment;
    const VkSampler* samplers;
    decltype(Textures::layouts_)& layouts;
    decltype(Textures::arenas_)& arenas;
    const ShaderLimits& limits;
    vulkan::ShadowCache& shadows;
    GeometryPlan& geometry;

    using Key = std::tuple<std::uint64_t, VkDeviceSize, MaterialFilter, const ShadowPlan*, std::vector<std::uint64_t>>;
    struct Group {
        std::shared_ptr<const MaterialLayout> layout;
        VkDeviceSize page, range;
        std::vector<VkDescriptorImageInfo> images;
    };
    struct Draw { std::size_t index, group; VkDeviceSize offset; };

    Key key{};
    std::map<Key, std::size_t> lookup{};
    std::vector<Group> groups{};
    std::vector<Draw> draws{};
    VkDeviceSize bytes{};
    std::uint32_t blocks{}, images{};

    // A palette is uploaded once per changed caster, shared by all depth
    // tiles and faces. Reuse the material arena and its aligned dynamic UBOs.
    struct Palette { VkDeviceSize offset; std::span<const float> rows; };
    std::vector<Palette> palettes{};
    std::map<std::pair<VkDeviceSize,VkDeviceSize>,std::uint32_t> skinGroups{};
    Result<vulkan::ShadowCache::Skin> palette(const ShadowSkin& skin,
                                              const std::shared_ptr<MaterialLayout>& layout) {
        if (!layout || !skin.stream || skin.rows.empty() || skin.rows.size()>limits.words ||
            skin.rows.size()!=12*skin.stream->skinJoints)
            return fail("Invalid Vulkan shadow palette");
        auto extra=geometry.geometryBuffer(skin.stream->version,{std::as_bytes(std::span(skin.stream->data)),{}});
        if (!extra) return std::unexpected(std::move(extra).error());
        const auto offset=bytes;
        const auto page=offset & ~VkDeviceSize{UINT32_MAX};
        const auto size=skin.rows.size()*sizeof(float);
        const auto stride=(size+alignment-1)&~(alignment-1);
        if (stride>SIZE_MAX-bytes || groups.size()==UINT32_MAX) return fail("Vulkan palette buffer overflow");
        auto [group,added]=skinGroups.try_emplace({page,size},static_cast<std::uint32_t>(groups.size()));
        if (added) {
            groups.push_back({layout,page,size,{}});
            ++blocks;
        }
        palettes.push_back({offset,skin.rows});
        bytes+=stride;
        return vulkan::ShadowCache::Skin{(*extra)->buffer,group->second,static_cast<std::uint32_t>(offset)};
    }

    Status add(TextureBatch& batch, std::size_t index, const Quad& quad, auto& resolve) {
        const auto& draw = *quad.shader;
        const auto& program = *draw.program;
        const auto size = program.uniformWords * sizeof(std::uint32_t);
        auto offset = size ? bytes : 0;
        const auto stride = (size + alignment - 1) & ~(alignment - 1);
        if (stride > SIZE_MAX - bytes) return fail("Vulkan material buffer size overflow");
        bytes += stride;
        auto& [version, page, filter, plan, sources] = key;
        version = program.version;
        page = offset & ~VkDeviceSize{UINT32_MAX};
        filter = quad.filter;
        plan = draw.shadows;
        sources.clear();
        for (const auto* texture : draw.textures) sources.push_back(texture->version());
        const auto [it, unique] = lookup.try_emplace(key, groups.size());
        draws.push_back({index, it->second, offset});
        if (!unique) return {};
        if (groups.size() == UINT32_MAX || sources.size() > UINT32_MAX - images)
            return fail("Too many Vulkan material descriptors in a frame");
        images += static_cast<std::uint32_t>(sources.size());
        blocks += size != 0;
        auto& layout = layouts[version];
        if (!layout) {
            auto candidate = std::make_shared<MaterialLayout>(device);
            if (auto status = candidate->init(layoutHandle, program); !status) return status;
            layout = std::move(candidate);
        }
        batch.layouts_.try_emplace(version, layout);
        const auto indexInGroups = groups.size();
        groups.emplace_back(Group{layout, page, size, {}}).images.reserve(sources.size());
        if (plan) {
            auto atlas = shadows.bind(batch.shadows_, *plan, layoutHandle,
                [&](const auto& model) { return geometry.modelBuffer(model); },
                [&](const ShadowMask& mask) -> Result<VkDescriptorSet> {
                    auto image = resolve(&mask.texture);
                    if (!image) return std::unexpected(std::move(image).error());
                    return (*image)->sets[mask.filter == MaterialFilter::Nearest];
                }, [&](const ShadowSkin& skin,const auto& layout) { return palette(skin,layout); });
            if (!atlas) return std::unexpected(std::move(atlas).error());
            groups[indexInGroups].images.push_back({samplers[1], *atlas, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
        }
        for (const auto* asset : draw.textures.subspan(plan ? 1 : 0)) {
            auto texture = resolve(asset);
            if (!texture) return std::unexpected(std::move(texture).error());
            groups[indexInGroups].images.push_back({samplers[filter == MaterialFilter::Nearest], (*texture)->view,
                                                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
        }
        return {};
    }

    Status finish(TextureBatch& batch, std::span<const Quad> quads) {
        std::erase_if(layouts, [&](const auto& entry) { return !batch.layouts_.contains(entry.first); });
        if (groups.empty()) return {};
        for (auto& arena : arenas) {
            if (arena.use_count() == 1) {
                batch.arena_ = arena;
                break;
            }
        }
        if (!batch.arena_)
            batch.arena_ = arenas.emplace_back(std::make_shared<MaterialArena>(device));
        auto& arena = *batch.arena_;
        if (auto status = arena.prepare(memory, bytes, groups, blocks, images); !status) return status;
        batch.shadows_.sets=arena.sets;
        for (const auto& palette:palettes)
            std::memcpy(arena.uniforms.data()+palette.offset,palette.rows.data(),palette.rows.size_bytes());
        batch.materials_.resize(draws.back().index + 1);
        for (const auto& draw : draws) {
            const auto& group = groups[draw.group];
            if (group.range)
                std::memcpy(arena.uniforms.data() + draw.offset,
                            quads[draw.index].shader->words.data(), group.range);
            batch.materials_[draw.index] = {group.layout->pipeline, arena.sets[draw.group],
                                             static_cast<std::uint32_t>(draw.offset)};
        }
        return {};
    }

    Status validate(const Quad& quad) const {
        if (quad.state.wireframe && !limits.wireframe) return fail("Wireframe unavailable on Vulkan device");
        if (!quad.shader) return {};
        const auto& draw = *quad.shader;
        if (!draw.program || draw.program->samplerCount != draw.textures.size() ||
            (draw.shadows && (!draw.program->extended || draw.textures.empty())) ||
            draw.program->wordCount != draw.words.size() || draw.program->uniformWords > draw.words.size() ||
            draw.pushConstants().size_bytes() > Pipeline::parameterBytes)
            return fail("Invalid Vulkan material parameter layout");
        if (!draw.program->geometry.spirv.empty() && !limits.geometry)
            return fail("Geometry shaders unavailable on Vulkan device");
        if (!draw.program->hull.spirv.empty() && !limits.tessellation)
            return fail("Tessellation unavailable on Vulkan device");
        return {};
    }

    Status bind(TextureBatch& batch, const Quad& quad, std::size_t i, std::size_t count, auto& resolve) {
        if (!quad.shader) return {};
        const auto& draw = *quad.shader;
        for (const auto* sampler : draw.textures) {
            if (!sampler || !*sampler) return fail("Missing Vulkan material sampler");
        }
        if (draw.program->extended) {
            if (draw.program->uniformWords > limits.words || draw.textures.size() > limits.samplers)
                return fail("Vulkan material exceeds device limits");
            if (!draw.program->hasMaterialSet()) return {};
            return add(batch, i, quad, resolve);
        }
        if (draw.textures.size() > std::tuple_size_v<TextureBatch::Samplers>)
            return fail("Invalid legacy Vulkan shader parameters");
        if (draw.textures.empty()) return {};
        if (batch.samplers_.empty()) batch.samplers_.resize(count);
        auto& sets = batch.samplers_[i];
        for (std::size_t j = 0; j < draw.textures.size(); ++j) {
            auto image = resolve(draw.textures[j]);
            if (!image) return fail(std::move(image).error());
            sets[j] = (*image)->sets[quad.filter == MaterialFilter::Nearest];
        }
        return {};
    }
};

Result<std::shared_ptr<const TextureBatch>> Textures::prepare(std::span<const Quad> quads) {
    const auto now = std::chrono::steady_clock::now();
    recycled_.advance(now);
    uploads_.advance(now);
    auto batch = std::make_shared<TextureBatch>();
    batch->descriptors_.reserve(quads.size());
    batch->images_.reserve(images_.size());
    UploadPlan upload;
    ImagePlan images{*batch, upload, gpu_.device, memory_, samplers_, layout_, maxSize_, images_, recycled_};
    GeometryPlan geometry{*batch, upload, gpu_.device, memory_, limits_, maxIndex_, models_};
    MaterialPlan materials{gpu_.device, memory_, layout_, alignment_, samplers_, layouts_, arenas_, limits_, shadows_, geometry};
    auto reject = [&](Status status) {
        images_.clear();
        models_.clear();
        shadows_.finish({});
        return std::unexpected(std::move(status).error());
    };
    for (std::size_t i = 0; i < quads.size(); ++i) {
        const auto& quad = quads[i];
        if (auto status = images.bind(quad); !status) return reject(std::move(status));
        if (Pipeline::builtInSprite(quad)) continue;
        batch->needsVariants_ = true;
        if (auto status = materials.validate(quad); !status) return reject(std::move(status));
        if (auto status = geometry.bind(quad, i, quads.size()); !status) return reject(std::move(status));
        if (auto status = materials.bind(*batch, quad, i, quads.size(), images); !status) return reject(std::move(status));
    }
    if (auto status = materials.finish(*batch, quads); !status) return reject(std::move(status));
    geometry.finish();
    images.finish();
    if (auto status = upload.stage(*batch, gpu_.device, memory_, uploads_); !status)
        return reject(std::move(status));
    shadows_.finish(batch->shadows_);
    return batch;
}

}
