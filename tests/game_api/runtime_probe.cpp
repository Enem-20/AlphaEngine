#include "runtime_probe.hpp"
#include <Alpha/Engine/Module.hpp>
#include <Alpha/Contracts/RenderFrame.hpp>

namespace test {
using namespace Alpha::Engine;
RuntimeProbe probe;

template<bool geometry> const Module* renderer() noexcept {
    static constexpr PresentationFeatures features{.nativeGeometry = geometry};
    static const Module api{
        .name = "RuntimeProbe",
        .create = [](const Host* host) noexcept -> void* {
            ++probe.creates;
            if (probe.onCreate) probe.onCreate(probe.context);
            return const_cast<Host*>(host);
        },
        .destroy = [](void*) noexcept { ++probe.destroys; },
        .phase = Phase::MainThread,
        .update = [](void* context, float) noexcept {
            if (auto* frame = static_cast<const Host*>(context)->frame) {
                probe.objects = frame->objectCount;
                probe.commands = frame->count;
            }
        },
        .graphicsInfo = [](void*) noexcept { return GraphicsInfo{GraphicsBackend::OpenGL}; },
        .services = exportServices<features>,
    };
    return &api;
}
const Module* geometryRenderer() noexcept { return renderer<true>(); }
const Module* commandRenderer() noexcept { return renderer<false>(); }
}
