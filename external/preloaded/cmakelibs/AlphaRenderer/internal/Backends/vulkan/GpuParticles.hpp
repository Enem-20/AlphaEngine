#pragma once

#include "Compute.hpp"
#include "MappedBuffer.hpp"
#include <cmath>
#include <cstring>
#include <numbers>

namespace Alpha::Engine::Render::vulkan {

// Accept the engine's ParticleEmitter without requiring an SDK dependency
// in the Vulkan backend. All positions and sizes are in viewport pixels.
template<class T>
concept ScreenEmitter = requires(const T& spec) {
    std::array<float, 10>{spec.rate, spec.life, spec.speed, spec.spread, spec.direction,
                          spec.gravity, spec.wind, spec.startSize, spec.endSize, spec.burst};
    std::array<unsigned, 2>{spec.startColor, spec.endColor};
};

class GpuParticles {
    struct Emitter {
        std::array<float, 4> motion, appearance, timing;
        std::array<std::uint32_t, 4> schedule;
    };
    static_assert(sizeof(Emitter) == 64);
    VkPhysicalDevice physical_{};
    ComputePass pass_;
    unsigned capacity_{}, maxBytes_{};

public:
    struct Sprite {
        std::array<float, 8> xy;
        std::array<float, 4> color, uv;
    };
    static_assert(sizeof(Sprite) == 64);
    struct Draw {
        VkPipeline pipeline{};
        VkPipelineLayout layout{};
        VkDescriptorSet texture{};
        std::uint32_t vertexBinding = 2, scaleOffset = 64;
    };
    // One slot per emitter and in-flight frame. Reuse after the frame fence.
    class Slot {
        friend class GpuParticles;
        MappedBuffer emitter_;
        ComputePass::Bindings bindings_;
        const GpuParticles* owner_{};
        VkBuffer sprites_{};
        unsigned count_{};
    public:
        explicit Slot(VkDevice device) : emitter_(device) {}
        unsigned count() const noexcept { return count_; }
    };

    GpuParticles(VkPhysicalDevice physical, VkDevice device, VkPipelineCache cache = {})
        : physical_(physical), pass_(device, cache) {}

    Status init(unsigned capacity) {
        if (capacity_ || !physical_ || !capacity || capacity > (1u << 24))
            return fail("Invalid GPU particle budget or device");
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(physical_, &properties);
        if (capacity > properties.limits.maxStorageBufferRange / sizeof(Sprite))
            return fail("GPU particle vertex buffer exceeds device limits");
        static constexpr std::uint32_t code[] =
#include "particles.comp.inc"
        ;
        static constexpr bool storage[]{true};
        constexpr ComputePass::Kernel shader{code, {64, 1, 1}, storage, storage};
        capacity_ = capacity;
        // Bound the work on nearly empty pools. Each invocation strides over
        // the remaining active slots for larger bursts.
        if (auto s = pass_.init(shader, properties.limits, {std::min(capacity, 4096u), 1}); !s) return s;
        maxBytes_ = properties.limits.maxStorageBufferRange;
        return {};
    }

    Status bind(Slot& slot, VkDescriptorPool pool, VkBuffer sprites, VkDeviceSize bytes) const {
        if (!maxBytes_ || !pool || !sprites || bytes < capacity_ * sizeof(Sprite) || bytes > maxBytes_)
            return fail("Invalid particle sprite storage");
        VkPhysicalDeviceMemoryProperties memory{};
        vkGetPhysicalDeviceMemoryProperties(physical_, &memory);
        if (auto s = slot.emitter_.reserve(memory, sizeof(Emitter), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT); !s) return s;
        const ComputePass::Target input[]{{.buffer=slot.emitter_.buffer()}}, output[]{{.buffer=sprites}};
        slot.owner_ = nullptr;
        if (auto s = pass_.bind(slot.bindings_, pool, {}, input, output); !s) return s;
        slot.owner_ = this;
        slot.sprites_ = sprites;
        slot.count_ = 0;
        return {};
    }

    // Time is absolute seconds since launch. If the emission rate exceeds
    // capacity the newest particles win. CPU work is constant per emitter.
    Status simulate(VkCommandBuffer cmd, Slot& slot, const ScreenEmitter auto& spec,
                    double seconds, float x, float y, unsigned seed = 1) const {
        slot.count_ = 0;
        if (!cmd || slot.owner_ != this || !std::isfinite(seconds) || seconds < 0)
            return fail("Invalid particle simulation");
        for (float value : {spec.rate, spec.life, spec.speed, spec.spread, spec.direction, spec.gravity,
                            spec.wind, spec.startSize, spec.endSize, spec.burst, x, y})
            if (!std::isfinite(value)) return fail("Non-finite particle parameter");
        if (spec.life <= 0 || spec.rate < 0 || spec.startSize < 0 || spec.endSize < 0 || spec.burst < 0)
            return fail("Invalid particle lifetime, rate, size or burst");
        const double born = std::floor(seconds * spec.rate);
        if (born > UINT32_MAX) return fail("Particle sequence exhausted");
        const double expired = std::floor(std::max(0.0, seconds - spec.life) * spec.rate);
        const auto live = std::min(capacity_, unsigned(born - expired));
        const auto initial = unsigned(std::min(float(capacity_), spec.burst));
        const auto burst = seconds < spec.life ? std::min(capacity_ - live, initial) : 0u;
        slot.count_ = burst + live;
        if (!slot.count_) return {};
        constexpr float radians = std::numbers::pi_v<float> / 180;
        const double period = live > 1 ? 1.0 / spec.rate : 0.0;
        const double oldest = live ? seconds - (born - live + 1) / spec.rate : 0.0;
        const Emitter params{
            {spec.wind, spec.gravity, spec.direction * radians, spec.spread * radians},
            {spec.speed, spec.life, spec.startSize, spec.endSize},
            {burst ? float(seconds) : 0.f, float(oldest), float(period), 0},
            {seed, initial + unsigned(born) - live, spec.startColor, spec.endColor}};
        std::memcpy(slot.emitter_.data(), &params, sizeof(params));
        pass_.record(cmd, slot.bindings_, {x, y, float(slot.count_), float(burst)});
        const VkMemoryBarrier vertices{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr,
                                       VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT};
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_VERTEX_INPUT_BIT,
                             0, 1, &vertices, 0, nullptr, 0, nullptr);
        return {};
    }

    // Inside the sprite render pass, after setting viewport and scissor.
    Status draw(VkCommandBuffer cmd, const Slot& slot, const Draw& draw, VkExtent2D viewport) const {
        if (!cmd || slot.owner_ != this || !draw.texture || !viewport.width || !viewport.height ||
            !draw.pipeline || !draw.layout)
            return fail("Invalid particle draw");
        if (!slot.count_) return {};
        const float scale[]{2.f / viewport.width, 2.f / viewport.height};
        constexpr VkDeviceSize offset = 0;
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, draw.pipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, draw.layout, 0, 1, &draw.texture, 0, nullptr);
        vkCmdBindVertexBuffers(cmd, draw.vertexBinding, 1, &slot.sprites_, &offset);
        vkCmdPushConstants(cmd, draw.layout, VK_SHADER_STAGE_VERTEX_BIT, draw.scaleOffset, sizeof(scale), scale);
        vkCmdDraw(cmd, 6, slot.count_, 0, 0);
        return {};
    }
};
}
