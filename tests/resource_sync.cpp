#include "Check.hpp"
#include "AssetServer.hpp"
#include "Protocol.hpp"
#include <curl/curl.h>
#include <openssl/rand.h>
#include <Alpha/Engine/Runtime.hpp>
#include <chrono>
#include <fstream>
#include <thread>

using namespace Alpha::Engine;
using namespace std::chrono_literals;

int main(int argc, char** argv) {
    CHECK(argc == 2);
    using namespace Alpha::Sync;
    namespace fs = std::filesystem;
    for (auto dir : {"local", "remote"})
        fs::create_directories(fs::path(dir) / "shaders");
    std::ofstream("remote/shaders/a.ashader") << "first";
    std::ofstream("remote/graphics.json") << "profile";
    std::ofstream("remote/startup.lua") << "no";
    std::ofstream("local/shaders/a.ashader") << "disk";
    for (auto path : {"../a.wav", "/absolute.png", "sub/../a.wav", "a.dll", "startup.lua", "a\\evil.wav"})
        CHECK(!allowed(path));
    Server server;
    server.root = fs::canonical("remote");
#ifndef _WIN32
    fs::remove("remote/redirect.png");
    fs::create_symlink(fs::absolute("local/shaders/a.ashader"), "remote/redirect.png");
    server.files = {"redirect.png"};
    CHECK(!server.snapshot());
#endif
    server.files = {"shaders/a.ashader", "graphics.json"};
    unsigned char bytes[32];
    CHECK(RAND_bytes(bytes, sizeof(bytes)) == 1);
    for (auto b : bytes) {
        server.key += "0123456789abcdef"[b >> 4];
        server.key += "0123456789abcdef"[b & 15];
    }
    std::jthread worker([&] { CHECK(server.serve() == 0); });
    while (!server.bound)
        std::this_thread::sleep_for(5ms);
    auto port = std::to_string(server.bound.load());
#ifdef _WIN32
    _putenv_s("ALPHA_ASSET_KEY", server.key.c_str());
    _putenv_s("ALPHA_ASSET_PORT", port.c_str());
#else
    setenv("ALPHA_ASSET_KEY", server.key.c_str(), 1);
    setenv("ALPHA_ASSET_PORT", port.c_str(), 1);
#endif
    auto* client = curl_easy_init();
    CHECK(client);
    auto url = "http://127.0.0.1:" + port + "/v1/" + std::string(32, '0') + "/-";
    curl_easy_setopt(client, CURLOPT_URL, url.c_str());
    curl_easy_setopt(client, CURLOPT_NOPROXY, "*");
    CHECK(curl_easy_perform(client) == CURLE_OK);
    long code = 0;
    curl_easy_getinfo(client, CURLINFO_RESPONSE_CODE, &code);
    curl_easy_cleanup(client);
    CHECK(code == 403);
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
    server.stop = true;
    CHECK(server.faults == 2);
    std::string disk;
    std::ifstream("local/shaders/a.ashader") >> disk;
    CHECK(disk == "disk" && !fs::exists("local/graphics.json"));
}
