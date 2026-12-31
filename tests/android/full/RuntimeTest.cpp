#include "Device.hpp"
#include "LuaCheck.hpp"
#include "AudioCheck.hpp"
#include "Archive.hpp"
#include <Alpha/Engine/GameSlot.hpp>
#include <cstdio>
#include <cstdlib>
#include <unistd.h>

namespace {
using namespace Alpha::Engine;
Status storage() {
    constexpr char name[] = "PROBE";
    constexpr unsigned first = 37, second = 42;
    if (GameSlot::exists(name).value_or(true) || GameSlot::write("../SAVE", &first, sizeof first))
        return fail("Invalid private save directory");
    if (auto status = GameSlot::write(name, &first, sizeof first); !status) return status;
    if (auto status = GameSlot::write(name, &second, sizeof second); !status) return status;
    unsigned bytes{};
    if (GameSlot::read(name, &bytes, sizeof bytes).value_or(0) != sizeof bytes || bytes != second)
        return fail("Android save did not round-trip");
    unsigned char invalid[2048]{};
    GameAssets assets;
    Android::setArchive(invalid, sizeof invalid);
    const auto opened = assets.open();
    Android::setArchive(nullptr, 0);
    if (opened || assets.open() || assets.isOpen()) return fail("Unexpected archive mount");
    return {};
}

Status exercise() {
    GameConfig config;
    config.workers = 2;
    auto runtime = Runtime::create(config);
    if (!runtime) return fail(runtime.error());
    auto caps = runtime->capabilities();
    if (!caps || !caps->lua || !caps->workers || caps->nativeGeometry) return fail("Incorrect Android capabilities");
    auto window = runtime->windows().main();
    if (!window || !window->isFocused() || window->width().value_or(0) != config.width ||
        window->height().value_or(0) != config.height) return fail("Invalid Android window");
    if (!window->setCamera(1, 2, 2) || window->camera().value_or(Camera2D{}) != Camera2D{1, 2, 2})
        return fail("Android camera change lost");
    if (auto status = Android::checkLua(*runtime); !status) return status;
    if (auto status = Android::checkAudio(runtime->audio()); !status) return status;
    FrameProfiler profiler;
    profiler.record(true);
    {
        auto frame = profiler.frame(*runtime);
        auto zone = FrameProfiler::zone(*runtime, "Android", "Test");
        if (auto status = runtime->tick(1.f/60); !status) return status;
    }
    if (profiler.latest().samples().empty()) return fail("Android profiler did not record");
    if (window->presentedFrames().value_or(0) != 1) return fail("Unreported Android frame");
    if (auto status = runtime->shutdown(); !status) return status;
    std::int16_t pcm[2]{};
    if (Android::pullAudio(pcm, 1)) return fail("Audio survived shutdown");
    return {};
}
}

int main() {
    static std::uint32_t pixels[320*240];
    Android::Surface surface{pixels, 320, 240, 320};
    Android::attach(&surface);
    char directory[] = "save-test-XXXXXX";
    if (!mkdtemp(directory)) return 1;
    Android::saveDirectory(directory);
    if (auto status = storage(); !status) {
        std::fprintf(stderr, "%s\n", status.error().c_str());
        return 1;
    }
    for (int i = 0; i < 2; ++i) {
        if (auto status = exercise(); !status) {
            std::fprintf(stderr, "%s\n", status.error().c_str());
            return 1;
        }
    }
    Android::attach(nullptr);
    Android::saveDirectory(nullptr);
    std::remove((std::string(directory) + "/PROBE.aslot").c_str());
    return rmdir(directory) != 0;
}
