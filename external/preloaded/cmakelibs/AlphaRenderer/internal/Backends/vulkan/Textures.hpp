#pragma once

#include "Presentation.hpp"
#include "DevicePool.hpp"
#include <Alpha/Contracts/GpuProfile.hpp>
#include "ReusePool.hpp"
#include "ShadowCache.hpp"
#include "TextureResidency.hpp"
#include "../RenderTypes.hpp"

#include <array>
#include <memory>
#include <unordered_map>

namespace Alpha::Engine::Render {

struct SampledImage;
struct MaterialArena;
struct IndexedImages;
namespace vulkan { class MappedBuffer; }

struct MaterialLayout {
    explicit MaterialLayout(VkDevice dev) : device(dev) {}
    MaterialLayout(const MaterialLayout&) = delete;
    MaterialLayout& operator=(const MaterialLayout&) = delete;
    ~MaterialLayout();
    Status init(VkDescriptorSetLayout albedo, const ShaderProgram&);
    VkDevice device;
    VkDescriptorSetLayout descriptors{};
    VkPipelineLayout pipeline{};
};

struct MeshBuffer {
    explicit MeshBuffer(VkDevice dev) : device(dev) {}
    MeshBuffer(const MeshBuffer&) = delete;
    MeshBuffer& operator=(const MeshBuffer&) = delete;
    ~MeshBuffer();
    VkDevice device;
    VkBuffer buffer{};
    vulkan::DeviceAllocation memory;
    VkDeviceSize indexOffset{};
    std::uint32_t indexCount{};
};

template<class T>
using GeometryCache = std::unordered_map<ResourceHandle<T>, std::shared_ptr<MeshBuffer>, ResourceHandleHash>;

class TextureBatch {
public:
    using Samplers = std::array<VkDescriptorSet, 3>;
    struct MaterialSet {
        VkPipelineLayout pipeline{};
        VkDescriptorSet set{};
        std::uint32_t offset{};
    };
    TextureBatch() = default;
    TextureBatch(const TextureBatch&) = delete;
    TextureBatch& operator=(const TextureBatch&) = delete;
    void upload(VkCommandBuffer command) const;
    const vulkan::ShadowCache::Batch& shadows() const noexcept { return shadows_; }
    std::span<const VkDescriptorSet> descriptors() const { return descriptors_; }
    VkDescriptorSetLayout indexedLayout() const { return indexedLayout_; }
    const std::shared_ptr<const IndexedImages>& indexedTable() const noexcept { return table_; }
    std::span<const std::uint32_t> textureIndices() const { return textureIndices_; }
    bool indexed(std::size_t i) const noexcept {
        return !textureIndices_.empty() && textureIndices_[i] != UINT32_MAX;
    }
    std::span<const std::shared_ptr<SampledImage>> images() const { return images_; }
    bool hasTransfers() const { return !copies_.empty() || !geometryCopies_.empty(); }
    bool needsVariants() const { return needsVariants_; }
    const Samplers& samplers(std::size_t index) const { return samplers_[index]; }
    const MaterialSet& material(std::size_t index) const { return materials_[index]; }
    const MeshBuffer& mesh(std::size_t index) const { return *meshes_[index]; }
    const MeshBuffer* level(MeshHandle handle) const {
        auto it = models_.find(handle);
        return it == models_.end() ? nullptr : it->second.get();
    }
    VkBuffer stream(std::size_t index) const { return streams_.empty() ? VK_NULL_HANDLE : streams_[index]; }
    std::shared_ptr<const MaterialLayout> materialLayout(std::uint64_t version) const {
        auto it = layouts_.find(version);
        return it == layouts_.end() ? nullptr : it->second;
    }

private:
    friend class Textures;
    struct Copy {
        VkImage image;
        VkBufferImageCopy region;
        unsigned levels{1};
        TextureEncoding encoding{};
    };
    std::shared_ptr<vulkan::MappedBuffer> staging_;
    vulkan::ShadowCache::Batch shadows_;
    std::vector<Copy> copies_;
    std::vector<std::shared_ptr<SampledImage>> images_;
    std::vector<VkDescriptorSet> descriptors_;
    VkDescriptorSetLayout indexedLayout_{};
    std::shared_ptr<const IndexedImages> table_;
    std::vector<std::uint32_t> textureIndices_;
    std::vector<Samplers> samplers_;
    std::shared_ptr<MaterialArena> arena_;
    std::vector<MaterialSet> materials_;
    std::unordered_map<std::uint64_t, std::shared_ptr<MaterialLayout>> layouts_;
    GeometryCache<Model> models_;
    GeometryCache<VertexStream> attributes_;
    std::vector<const MeshBuffer*> meshes_;
    std::vector<VkBuffer> streams_;
    std::vector<std::pair<VkBuffer, VkBufferCopy>> geometryCopies_;
    bool needsVariants_{};
};

class Textures {
public:
    explicit Textures(const VulkanDevice& gpu) : gpu_(gpu) {}
    ~Textures();
    Textures(const Textures&) = delete;
    Textures& operator=(const Textures&) = delete;
    Status init();
    VkDescriptorSetLayout layout() const { return layout_; }
    GpuMemory memory() const noexcept;
    ShaderLimits limits() const noexcept { return limits_; }
    Result<std::shared_ptr<const TextureBatch>> prepare(std::span<const Quad> quads, bool allowIndexing = true,
                                                       vulkan::TextureView view = {});
    bool bindlessTextures() const noexcept { return indexedLayout_ != VK_NULL_HANDLE; }

private:
    const VulkanDevice& gpu_;
    vulkan::ShadowCache shadows_{gpu_};
    vulkan::DevicePool imagePool_, geometryPool_;
    vulkan::TextureResidency residency_;
    VkPhysicalDeviceMemoryProperties memory_{};
    std::uint32_t maxSize_{};
    std::uint32_t maxIndex_{};
    ShaderLimits limits_{0, 0};
    VkDeviceSize alignment_{};
    VkDescriptorSetLayout layout_{};
    VkDescriptorSetLayout indexedLayout_{};
    std::vector<VkDescriptorImageInfo> bindings_;
    std::vector<std::shared_ptr<IndexedImages>> tables_;
    VkSampler samplers_[2]{};
    std::unordered_map<TextureHandle, std::shared_ptr<SampledImage>, ResourceHandleHash> images_;
    std::unordered_map<std::uint64_t, std::shared_ptr<MaterialLayout>> layouts_;
    GeometryCache<Model> models_;
    GeometryCache<VertexStream> attributes_;
    std::vector<std::shared_ptr<MaterialArena>> arenas_;
    vulkan::ReusePool<SampledImage> recycled_{16ull << 20, 64};
    vulkan::ReusePool<SampledImage> streamed_{16ull << 20, 64};
    vulkan::ReusePool<vulkan::MappedBuffer> uploads_{16ull << 20, 8};

    struct UploadPlan;
    struct ImagePlan;
    struct GeometryPlan;
    struct MaterialPlan;
    Status finalizeTable(TextureBatch&);
};

}
