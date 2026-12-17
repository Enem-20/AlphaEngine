#include "Check.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <chrono>
#include <fstream>
#include <thread>

using namespace Alpha::Engine;
using namespace std::chrono_literals;

int main(int argc, char** argv) {
    CHECK(argc == 2);
    auto runtime = MUST(Runtime::create({.workers = 2, .assetRoot = "local", .headless = true}));
    MUST(runtime.loadModule(argv[1]));
    auto waitFor = [&](std::string_view expected) {
        auto until = std::chrono::steady_clock::now() + 5s;
        for (;;) {
            MUST(runtime.tick(1.f / 60.f));
            auto data = MUST(runtime.loadResource("shaders/a.ashader").get());
            CHECK(data.bytes != "bad");
            if (data.bytes == expected) return data.version;
            CHECK(std::chrono::steady_clock::now() < until);
            std::this_thread::sleep_for(10ms);
        }
    };
    const auto first = waitFor("first");
    CHECK(MUST(runtime.loadResource("./shaders/a.ashader").get()).version == first);
    CHECK(MUST(runtime.loadResource("shaders//./a.ashader").get()).version == first);
    MUST(runtime.invalidateResource("shaders/a.ashader"));
    auto invalidated = waitFor("first");
    CHECK(invalidated != first);
    auto profile = MUST(runtime.loadResource("graphics.json").get());
    CHECK(profile.bytes == "profile");
    CHECK_ERROR(runtime.loadResource("../shaders/a.ashader").get());
    CHECK_ERROR(runtime.loadResource("startup.lua").get());
    std::ofstream("remote/shaders/a.ashader") << "other";
    auto updated = waitFor("other");
    CHECK(updated != invalidated);
    CHECK(MUST(runtime.loadResource("graphics.json").get()).version == profile.version);
    CHECK(std::remove("remote/shaders/a.ashader") == 0);
    CHECK(waitFor("disk") != updated);
    MUST(runtime.unloadModule("AlphaResources"));
}
