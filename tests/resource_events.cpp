#include "Check.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <chrono>
#include <fstream>
#include <thread>

using namespace Alpha::Engine;
namespace fs = std::filesystem;

#if ALPHA_TEST_STATIC
extern "C" const Module* alphaModule_AlphaResources() noexcept;
#endif

namespace {
const Host* services{};
const Module* observer() noexcept {
    static const Module descriptor{
        .name = "Observer",
        .create = [](const Host* host) noexcept -> void* { services = host; return &services; },
        .destroy = [](void*) noexcept { services = nullptr; }
    };
    return &descriptor;
}

const Module* polling() noexcept {
    static const Resources resources{
        .read = [](void*, const char*, Receive, void*) noexcept { return false; },
        .invalidate = [](void*, const char*) noexcept {},
        .changed = nullptr
    };
    static const Module descriptor{.name = "PollingProvider", .resources = &resources};
    return &descriptor;
}
}

int main(int argc, char** argv) {
    const fs::path root = "resource-events";
    const fs::path path = root / "shaders" / "fxaa.ashader";
    MUST(writeDocumentFile(path, "initial"));
    auto runtime = MUST(Runtime::create({.workers = 1, .assetRoot = root, .headless = true}));
    CHECK_ERROR(runtime.loadBuiltin(nullptr));
    MUST(runtime.loadBuiltin(observer));
#if ALPHA_TEST_STATIC
    CHECK_ERROR(runtime.loadModule("no-plugin.so"));
    MUST(runtime.loadBuiltin(alphaModule_AlphaResources));
#else
    CHECK(argc == 2);
    MUST(runtime.loadModule(argv[1]));
#endif
    auto revision = [] { return services->resourceRevision(); };
    auto tick = [&] { MUST(runtime.tick(0)); return revision(); };
    auto read = [&] { return MUST(runtime.loadResource("shaders/fxaa.ashader").get()); };
    auto changed = [&](std::uint64_t before) {
        for (int i = 0; i < 500; ++i) {
            if (tick() != before) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        return false;
    };
    auto initial = read();
    const auto old = tick();
    CHECK(old && initial.bytes == "initial");
    CHECK((tick() != old) == bool(ALPHA_TEST_POLL));
    const auto before = revision();
    MUST(writeDocumentFile(path, "atomic replacement"));
#if ALPHA_TEST_OFF
    CHECK(tick() == before);
#else
    CHECK(changed(before));
#endif
    MUST(runtime.invalidateResource("shaders/fxaa.ashader"));
    CHECK(revision() != before);
    auto next = read();
    CHECK(next.bytes == "atomic replacement" && initial.version != next.version);
    CHECK(initial.bytes == "initial");
    const auto saved = revision();
    MUST(runtime.resources().save("player.asav", 42));
    CHECK(revision() != saved && MUST(runtime.resources().load<int>("player.asav")) == 42);
#if !ALPHA_TEST_OFF
    const auto start = tick();
    const auto nested = root / "new" / "deeper" / "material.mat";
    MUST(writeDocumentFile(nested, "first"));
    CHECK(changed(start));
    const auto created = tick();
    std::ofstream(nested, std::ios::binary) << "direct edit";
    CHECK(changed(created));
    const auto edited = tick();
    std::error_code error;
    CHECK(fs::remove(nested, error) && !error);
    CHECK(changed(edited));
#endif
    const auto original = MUST(runtime.currentSettings());
    auto filtered = original;
    filtered.hotReload.groups["scripts"] = false;
    filtered.hotReload.files["scripts/live.lua"] = true;
    MUST(writeDocumentFile(root / "scripts/pinned.lua", "old"));
    MUST(writeDocumentFile(root / "scripts/live.lua", "old"));
    auto script = [&](const char* name) { return MUST(runtime.loadResource(name).get()); };
    const auto pinned = script("scripts/pinned.lua");
    const auto live = script("scripts/live.lua");
    MUST(runtime.applySettings(filtered));
    CHECK(MUST(runtime.currentSettings()).hotReload == filtered.hotReload);
    const auto policyStart = tick();
    MUST(writeDocumentFile(root / "scripts/pinned.lua", "edited script"));
    MUST(writeDocumentFile(root / "scripts/live.lua", "live edit"));
#if !ALPHA_TEST_OFF
    CHECK(changed(policyStart));
#else
    CHECK(tick() == policyStart);
#endif
    const auto refreshed = script("./scripts/./live.lua");
    CHECK(refreshed.bytes == "live edit" && refreshed.version != live.version);
    CHECK(script("scripts/pinned.lua").version == pinned.version);

    const auto unrelated = tick();
    MUST(writeDocumentFile(path, "another shader edit"));
#if !ALPHA_TEST_OFF
    CHECK(changed(unrelated));
#else
    MUST(runtime.invalidateResource("shaders/fxaa.ashader"));
    CHECK(revision() != unrelated);
#endif
    const auto stillPinned = script("scripts/pinned.lua");
    CHECK(stillPinned.bytes == pinned.bytes && stillPinned.version == pinned.version);
    MUST(runtime.invalidateResource("scripts/pinned.lua"));
    const auto explicitEdit = script("scripts/pinned.lua");
    CHECK(explicitEdit.bytes == "edited script" && explicitEdit.version != pinned.version);

    MUST(writeDocumentFile(root / "scripts/pinned.lua", "changed while disabled"));
    const auto disabled = tick();
    CHECK(script("scripts/pinned.lua").version == explicitEdit.version);
    MUST(runtime.applySettings(original));
    CHECK(tick() != disabled);
    const auto resumed = script("scripts/pinned.lua");
    CHECK(resumed.bytes == "changed while disabled" && resumed.version != explicitEdit.version);

    MUST(runtime.unloadModule("AlphaResources"));
    MUST(runtime.loadBuiltin(polling));
    const auto pollingStart = revision();
#ifdef ALPHA_DISABLE_HOT_RELOAD
    CHECK(tick() == pollingStart);
#else
    CHECK(tick() != pollingStart);
#endif
    MUST(runtime.unloadModule("PollingProvider"));
    MUST(runtime.unloadModule("Observer"));
    CHECK(!services);
}
