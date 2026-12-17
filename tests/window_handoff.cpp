#include "Check.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <vector>

using namespace Alpha::Engine;

namespace {
struct Provider {
    const detail::WindowService* service{};
    int suspended{}, resumed{}, destroyed{};
};
Provider original, rejected, replacement;
Provider* owner{};

template<Provider& state>
const Module* provider() noexcept {
    static constexpr WindowProvider windows{
        .suspend = [](void* instance) noexcept {
            CHECK(instance == &state && owner == &state);
            owner = nullptr;
            ++state.suspended;
            return true;
        },
        .resume = [](void* instance) noexcept {
            CHECK(instance == &state && !owner && !state.destroyed);
            owner = &state;
            ++state.resumed;
            return true;
        }
    };
    static const Module descriptor{
        .name = "TestWindows",
        .create = [](const Host* host) noexcept -> void* {
            CHECK(!owner);
            owner = &state;
            state.service = host->windowService;
            if (&state == &rejected) host->reportError(host->context, "Cannot acquire surface");
            return &state;
        },
        .destroy = [](void* instance) noexcept {
            CHECK(instance == &state);
            if (owner == &state) owner = nullptr;
            ++state.destroyed;
        },
        .services = exportServices<windows>
    };
    return &descriptor;
}

void checkReplay(const Window& main, const Window& preview) {
    CHECK(main.isOpen() && preview.isOpen());
    CHECK(MUST(preview.title()) == "Preview");
    CHECK(MUST(preview.camera()) == Camera2D{2, 3, 4});
    std::vector<WindowId> created;
    const auto& service = *owner->service;
    service.drain(service.context, [](void* out, const detail::WindowEdit& edit) noexcept {
        CHECK(edit.op == detail::WindowOp::Create);
        static_cast<std::vector<WindowId>*>(out)->push_back(edit.id);
    }, &created);
    CHECK(created == std::vector<WindowId>{main.id(), preview.id()});
}
}

int main() {
    auto runtime = MUST(Runtime::create({.workers = 1}));
    static Module descriptor = *provider<original>();
    const auto entry = []() noexcept -> const Module* { return &descriptor; };
    static constexpr WindowProvider incomplete{.suspend = [](void*) noexcept { return true; }};
    descriptor.services = exportServices<incomplete>;
    CHECK_ERROR(runtime.loadBuiltin(entry));
    descriptor = *provider<original>();
    static constexpr WindowProvider duplicate{};
    descriptor.services = exportServices<duplicate, duplicate>;
    CHECK_ERROR(runtime.loadBuiltin(entry));
    descriptor = *provider<original>();
    descriptor.create = nullptr;
    descriptor.destroy = nullptr;
    CHECK_ERROR(runtime.loadBuiltin(entry));
    CHECK(!owner);

    descriptor = *provider<original>();
    descriptor.abi = ModuleABI - 1;
    CHECK_ERROR(runtime.loadBuiltin(entry));
    MUST(runtime.loadBuiltin(provider<original>));
    const auto windows = runtime.windows();
    const auto main = MUST(windows.main());
    const auto preview = MUST(windows.create("Preview", 320, 200));
    MUST(preview.setCamera(2, 3, 4));
    checkReplay(main, preview);

    auto failure = runtime.loadBuiltin(provider<rejected>);
    CHECK(!failure && failure.error().contains("Cannot acquire surface"));
    CHECK(owner == &original && rejected.destroyed == 1);
    CHECK(original.suspended == 1 && original.resumed == 1 && !original.destroyed);
    checkReplay(main, preview);

    MUST(runtime.loadBuiltin(provider<replacement>));
    CHECK(owner == &replacement && !replacement.resumed);
    CHECK(original.suspended == 2 && original.resumed == 1 && original.destroyed == 1);
    checkReplay(main, preview);
    MUST(runtime.unloadModule("TestWindows"));
    CHECK(!owner && replacement.destroyed == 1 && !windows.count());
}
