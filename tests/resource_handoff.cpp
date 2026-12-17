#include "Check.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <chrono>
#include <semaphore>
#include <thread>

using namespace Alpha::Engine;
using namespace std::chrono_literals;

namespace {
std::binary_semaphore entered{0}, resume{0};
const Host* host{};
int destroyed{};
std::thread::id retiredOn;

template<bool slow>
const Module* provider() noexcept {
    static constexpr Resources api{
        .read = [](void*, const char*, Receive receive, void* context) noexcept {
            if constexpr (slow) {
                entered.release();
                if (!resume.try_acquire_for(5s)) return false;
            }
            receive(context, "", 0, slow ? 1 : 2);
            return true;
        },
        .invalidate = [](void*, const char*) noexcept {}
    };
    static const Module module{
        .name = "Store",
        .create = [](const Host* services) noexcept -> void* {
            host = services;
            return &host;
        },
        .destroy = [](void*) noexcept {
            if constexpr (slow) {
                ++destroyed;
                retiredOn = std::this_thread::get_id();
            }
        },
        .resources = &api
    };
    return &module;
}

std::uint64_t readVersion(const Host& services) {
    std::uint64_t version{};
    CHECK(services.readResource(services.context, "example", [](void* out, const char*, std::size_t,
                                                               std::uint64_t value) noexcept {
        *static_cast<std::uint64_t*>(out) = value;
    }, &version));
    return version;
}
}

int main() {
    auto game = MUST(Runtime::create({.workers = 2, .headless = true}));
    MUST(game.loadBuiltin(provider<true>));
    std::jthread reader([services = host] { CHECK(readVersion(*services) == 1); });
    CHECK(entered.try_acquire_for(5s));
    MUST(game.loadBuiltin(provider<false>));
    CHECK(readVersion(*host) == 2);
    MUST(game.tick(.01f));
    CHECK(!destroyed);
    resume.release();
    reader.join();
    MUST(game.tick(.01f));
    CHECK(destroyed == 1 && retiredOn == std::this_thread::get_id());
}
