#include "Check.hpp"
#include <Alpha/Engine/Runtime.hpp>

using namespace Alpha::Engine;

namespace {
int calls{};
const Module* original() noexcept {
    static constexpr Module module{
        .name = "Reloadable",
        .update = [](void*, float) noexcept { ++calls; }
    };
    return &module;
}

const Module* mismatched() noexcept {
    static constexpr Module module{.abi = ModuleABI - 1, .name = "Reloadable"};
    return &module;
}

const Module* rebuilt() noexcept {
    static constexpr Module module{
        .name = "Reloadable",
        .update = [](void*, float) noexcept { calls += 10; }
    };
    return &module;
}
}

int main() {
    auto runtime = MUST(Runtime::create({.workers = 1, .headless = true}));
    MUST(runtime.loadBuiltin(original));
    MUST(runtime.tick(.01f));
    CHECK(calls == 1);
    auto failure = runtime.loadBuiltin(mismatched);
    CHECK(!failure && failure.error().contains("engine " + std::to_string(ModuleABI)));
    CHECK(failure.error().contains("module " + std::to_string(ModuleABI - 1)));
    CHECK(failure.error().contains("Rebuild"));
    MUST(runtime.tick(.01f));
    CHECK(calls == 2);
    MUST(runtime.loadBuiltin(rebuilt));
    MUST(runtime.tick(.01f));
    CHECK(calls == 12);
}
