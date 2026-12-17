#include <Alpha/Engine/Module.hpp>
#include <new>

ALPHA_MODULE const Alpha::Engine::Module* alphaModule() noexcept {
    static constexpr Alpha::Engine::Module module{
        .name = "Service",
        .create = [](const Alpha::Engine::Host*) noexcept -> void* { return new (std::nothrow) int(API_VERSION); },
        .destroy = [](void* state) noexcept { delete static_cast<int*>(state); }
    };
    return &module;
}
