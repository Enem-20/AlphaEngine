#include "Visibility.hpp"
#include "VisibilityDepth.hpp"
#include "SpriteStream.hpp"
#include "Textures.hpp"

namespace Alpha::Engine::Render::vulkan {
namespace {
constexpr std::uint32_t code[] =
#include "visibility.comp.inc"
;

struct Parameters {
    Vec3 center;
    float aspect;
    Vec3 radius;
    float distance;
    std::array<std::uint32_t, 4> indices{};
    std::uint32_t count{}, srcStart{}, srcIndices{UINT32_MAX}, outputStart{};
    std::uint32_t command{}, dstIndices{}, useDepth{}, phase{};
};
static_assert(sizeof(Parameters) == 80 && sizeof(MeshInstance) == 28 * sizeof(std::uint32_t));
static_assert(sizeof(VkDrawIndexedIndirectCommand) == 5 * sizeof(std::uint32_t));

struct Dispatch {
    std::uint32_t first;
    Parameters params;
    std::array<const MeshBuffer*, 4> levels{};
    std::uint32_t groups() const noexcept { return (params.count + 63) / 64; }
    std::uint32_t chunks() const noexcept { return (groups() + 63) / 64; }
    std::uint32_t words() const noexcept { return chunks() * 20 + groups() * 8; }
};
}

// One device-local allocation split into two disjoint descriptor ranges:
// compact vertices + texture indices, followed by indirect commands + masks.
struct Visibility::Resources {
    VkDevice device;
    VisibilityDepth depth;
    std::vector<Dispatch> jobs;
    VkDescriptorSetLayout descriptors{};
    VkPipelineLayout layout{};
    VkPipeline pipeline{};
    VkDescriptorPool pool{};
    VkDescriptorSet set{};
    VkBuffer buffer{};
    VkDeviceMemory allocation{};
    VkDeviceSize capacity{}, commands{};

    explicit Resources(VkDevice dev) : device(dev), depth(dev) {}
    Resources(const Resources&) = delete;
    Resources& operator=(const Resources&) = delete;
    ~Resources() {
        vkDestroyBuffer(device, buffer, nullptr);
        vkFreeMemory(device, allocation, nullptr);
        vkDestroyDescriptorPool(device, pool, nullptr);
        vkDestroyPipeline(device, pipeline, nullptr);
        vkDestroyPipelineLayout(device, layout, nullptr);
        vkDestroyDescriptorSetLayout(device, descriptors, nullptr);
    }

    Status init(VkPipelineCache cache) {
        constexpr auto storage = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        std::array<VkDescriptorSetLayoutBinding, 4> bindings{};
        for (unsigned i = 0; i < bindings.size(); ++i)
            bindings[i] = {i, storage, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        const VkDescriptorSetLayoutCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
                                                   nullptr, 0, 4, bindings.data()};
        if (auto status = createHandle(descriptors, "Visibility descriptors", vkCreateDescriptorSetLayout,
                                        device, &info); !status) return status;
        constexpr VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(Parameters)};
        const VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0,
                                                    1, &descriptors, 1, &range};
        if (auto status = createHandle(layout, "Visibility layout", vkCreatePipelineLayout,
                                        device, &layoutInfo); !status) return status;
        const VkDescriptorPoolSize size{storage, 4};
        const VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, 1, 1, &size};
        if (auto status = createHandle(pool, "Visibility descriptor pool", vkCreateDescriptorPool,
                                        device, &poolInfo); !status) return status;
        const VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, pool, 1,
                                                &descriptors};
        if (auto status = check(vkAllocateDescriptorSets(device, &alloc, &set), "Visibility set"); !status) return status;
        VkShaderModule module{};
        const VkShaderModuleCreateInfo shader{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, nullptr, 0, sizeof(code), code};
        if (auto status = createHandle(module, "Visibility shader", vkCreateShaderModule, device, &shader); !status)
            return status;
        const VkPipelineShaderStageCreateInfo stage{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0,
                                                   VK_SHADER_STAGE_COMPUTE_BIT, module, "main", nullptr};
        const VkComputePipelineCreateInfo kernel{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, nullptr, 0, stage,
                                                 layout, VK_NULL_HANDLE, -1};
        auto result = createHandle(pipeline, "Visibility pipeline", vkCreateComputePipelines, device, cache, 1u, &kernel);
        vkDestroyShaderModule(device, module, nullptr);
        return result;
    }

    Status reserve(VkPhysicalDevice gpu, VkDeviceSize bytes) {
        if (bytes <= capacity) return {};
        const auto size = std::max(bytes, capacity + capacity/2);
        vkDestroyBuffer(device, buffer, nullptr);
        vkFreeMemory(device, allocation, nullptr);
        buffer = {};
        allocation = {};
        capacity = 0;
        VkPhysicalDeviceMemoryProperties memory{};
        vkGetPhysicalDeviceMemoryProperties(gpu, &memory);
        constexpr auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT |
                               VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
        if (auto status = createBuffer(device, memory, size, usage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                                       buffer, allocation); !status) return status;
        capacity = size;
        return {};
    }

    void bind(VkDescriptorBufferInfo input, VkDeviceSize workBytes) const {
        const VkDescriptorBufferInfo buffers[]{input, {buffer, 0, commands}, {buffer, commands, workBytes},
                                               depth ? depth.binding() : input};
        std::array<VkWriteDescriptorSet, 4> writes{};
        for (unsigned i = 0; i < writes.size(); ++i)
            writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, i, 0, 1,
                         VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &buffers[i], nullptr};
        vkUpdateDescriptorSets(device, writes.size(), writes.data(), 0, nullptr);
    }
};

Visibility::Visibility(const VulkanDevice& gpu) : gpu_(gpu) {}
Visibility::~Visibility() = default;
std::size_t Visibility::size() const noexcept { return resources_ ? resources_->jobs.size() : 0; }
VkDeviceSize Visibility::bytes() const noexcept {
    return resources_ ? resources_->capacity + (resources_->depth.binding().buffer ? sizeof(DepthPyramid) : 0) : 0;
}

Status Visibility::prepare(const SpriteStream& stream, std::span<const Quad> quads,
                           const TextureBatch& textures, VkExtent2D extent) {
    if (resources_) resources_->jobs.clear();
    const auto& list = stream.draws();
    if (!list.visibility() || gpu_.gpuVisibility == GpuVisibility::Off || !stream.storage() ||
        list.meshes() < MeshVisibility::minimumInstances || !extent.width || !extent.height) return {};
    const auto input = stream.indexOffset() + (textures.textureIndices().empty() ? 0 :
                       VkDeviceSize(list.sprites() + list.meshes()) * sizeof(std::uint32_t));
    // Vulkan 1.0 guarantees 128 MiB per storage descriptor, 256-byte offset
    // alignment or finer, and >= 65535 workgroups on the X axis.
    if (input > (128u << 20)) return {};
    std::uint32_t words{}, count{};
    bool indexed = false;
    const VisibilityGrid* grid{};
    for (const auto& run : list.runs()) {
        const auto& quad = quads[run.first];
        const auto* plan = quad.gpuVisibility;
        if (!plan || !instanceMesh(quad) || (run.count < MeshVisibility::minimumInstances && !plan->lodDistance))
            continue;
        if (!resources_) {
            auto resources = std::make_unique<Resources>(gpu_.device);
            if (auto status = resources->init(gpu_.pipelineCache.get()); !status) return status;
            resources_ = std::move(resources);
        }
        if (!grid) grid = plan->grid;
        auto& job = resources_->jobs.emplace_back(Dispatch{run.first, {plan->center,
            float(extent.width) / float(extent.height), plan->half, plan->lodDistance}});
        job.levels[0] = &textures.mesh(run.first);
        for (unsigned i = 0; i < plan->levels.size(); ++i)
            if (auto* model = plan->levels[i]) job.levels[i+1] = textures.level(model->handle());
        auto& p = job.params;
        for (unsigned i = 0; i < job.levels.size(); ++i)
            if (job.levels[i]) p.indices[i] = job.levels[i]->indexCount;
        p.count = run.count;
        p.srcStart = static_cast<std::uint32_t>((stream.meshOffset() + run.instance * sizeof(MeshInstance)) / 4);
        if (textures.indexed(run.first)) {
            p.srcIndices = static_cast<std::uint32_t>(stream.indexOffset() / 4) + list.sprites() + run.instance;
            indexed = true;
        }
        p.outputStart = count;
        p.command = words;
        p.useDepth = grid && grid == plan->grid;
        words += job.words();
        count += run.count;
    }
    if (!count) return {};
    auto& r = *resources_;
    const auto meshWords = static_cast<std::uint32_t>(count * sizeof(MeshInstance) / 4);
    for (auto& job : r.jobs) job.params.dstIndices = meshWords;
    r.commands = (4ull * (meshWords + (indexed ? count : 0)) + 255) & ~VkDeviceSize{255};
    if (auto status = r.reserve(gpu_.physical, r.commands + 4ull * words); !status) return status;
    if (auto status = r.depth.prepare(gpu_, grid); !status) return status;
    r.bind({stream.buffer(), 0, input}, 4ull * words);
    return {};
}

void Visibility::record(VkCommandBuffer cmd) const {
    if (!size()) return;
    const auto& r = *resources_;
    constexpr auto compute = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, r.pipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, r.layout, 0, 1, &r.set, 0, nullptr);
    for (unsigned phase = 0; phase < 2; ++phase) {
        for (const auto& job : r.jobs) {
            auto params = job.params;
            params.phase = phase;
            vkCmdPushConstants(cmd, r.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(params), &params);
            vkCmdDispatch(cmd, job.groups(), 1, 1);
        }
        const VkAccessFlags reads = phase ? VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT :
                                            VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
        const VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_WRITE_BIT, reads};
        vkCmdPipelineBarrier(cmd, compute, phase ? VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT |
                             VK_PIPELINE_STAGE_VERTEX_INPUT_BIT : compute, 0, 1, &barrier, 0, nullptr, 0, nullptr);
    }
}

bool Visibility::draw(VkCommandBuffer cmd, std::uint32_t first) const {
    if (!size()) return false;
    const auto& r = *resources_;
    const auto job = std::ranges::lower_bound(r.jobs, first, {}, &Dispatch::first);
    if (job == r.jobs.end() || job->first != first) return false;
    constexpr VkDeviceSize zero = 0;
    vkCmdBindVertexBuffers(cmd, SpriteStream::meshBinding, 1, &r.buffer, &zero);
    if (job->params.srcIndices != UINT32_MAX) {
        const VkDeviceSize offset = job->params.dstIndices * 4;
        vkCmdBindVertexBuffers(cmd, SpriteStream::indexBinding, 1, &r.buffer, &offset);
    }
    constexpr auto stride = sizeof(VkDrawIndexedIndirectCommand);
    const auto chunks = job->chunks();
    const auto step = gpu_.multiDrawIndirect ? 64u : 1u;
    for (unsigned i = 0; i < job->levels.size(); ++i) {
        const auto* model = job->levels[i];
        if (!model) continue;
        vkCmdBindVertexBuffers(cmd, 0, 1, &model->buffer, &zero);
        vkCmdBindIndexBuffer(cmd, model->buffer, model->indexOffset, VK_INDEX_TYPE_UINT32);
        const auto base = r.commands + job->params.command * 4 + i * chunks * stride;
        for (unsigned j = 0; j < chunks; j += step)
            vkCmdDrawIndexedIndirect(cmd, r.buffer, base + j * stride, std::min(step, chunks-j), stride);
    }
    return true;
}
}
