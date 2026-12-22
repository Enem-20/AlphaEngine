#pragma once

#include <Alpha/Engine/detail/ModuleEntry.hpp>

namespace test {
struct RuntimeProbe {
    void* context{};
    void (*onCreate)(void*){};
    unsigned creates{}, destroys{}, objects{}, commands{};
};
extern RuntimeProbe probe;
const Alpha::Engine::Module* geometryRenderer() noexcept;
const Alpha::Engine::Module* commandRenderer() noexcept;
}
