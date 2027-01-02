#include "Compute.hpp"
#include "../Shader.hpp"

namespace Alpha::Engine::Render {

Status ComputePass::init(const ShaderProgram& shader, const VkPhysicalDeviceLimits& limits, VkExtent2D size) {
    if (shader.computeInputs.size() != shader.inputBuffers.size() ||
        shader.computeOutputs.size() != shader.outputBuffers.size())
        return fail("Compute resource types are missing");
    return initialize(shader, limits, size);
}

}
