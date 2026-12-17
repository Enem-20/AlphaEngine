#include "Check.hpp"
#include <Alpha/Engine/Runtime.hpp>

#include <array>
#include <atomic>
#include <latch>
#include <limits>
#include <thread>

namespace {
using namespace Alpha::Engine;

void basic() {
    auto first = MUST(Runtime::create({.workers = 1, .headless = true}));
    auto second = MUST(Runtime::create({.workers = 1, .headless = true}));
    auto exchange = first.shared();
    CHECK_ERROR(Shared{}.add("score", 1));
    CHECK_ERROR(exchange.set("", "invalid"));
    CHECK_ERROR(exchange.get("absent"));
    CHECK_ERROR(exchange.take("absent"));
    MUST(exchange.push("pending", "old"));
    MUST(exchange.set("pending", std::string("a\0b", 3)));
    MUST(exchange.push("pending", {}));
    CHECK_ERROR(second.shared().get("pending"));
    CHECK(MUST(exchange.get("pending")) == std::string("a\0b", 3));
    CHECK(MUST(first.shared().take("pending")) == std::string("a\0b", 3));
    CHECK(MUST(exchange.take("pending")).empty());
    CHECK_ERROR(exchange.take("pending"));

    constexpr auto limit = std::int64_t{1} << 53;
    CHECK(MUST(exchange.add("score", 0)) == 0);
    CHECK(MUST(exchange.add("score", limit)) == limit);
    CHECK_ERROR(exchange.add("score", 1));
    CHECK_ERROR(exchange.add("score", std::numeric_limits<std::int64_t>::min()));
    CHECK(MUST(exchange.add("score", -limit)) == 0);
    CHECK(MUST(exchange.add("score", -limit)) == -limit);
    CHECK_ERROR(exchange.add("score", -1));
    CHECK(MUST(exchange.add("score", 0)) == -limit);
    CHECK(MUST(second.shared().add("score", 0)) == 0);
}

void producers() {
    auto runtime = MUST(Runtime::create({.workers = 4, .headless = true}));
    constexpr std::size_t count = 800;
    auto exchange = runtime.shared();
    auto write = [exchange](std::string_view producer) {
        for (std::size_t i = 0; i < count; ++i) {
            MUST(exchange.add("total", 1));
            MUST(exchange.push(producer, std::to_string(i)));
        }
    };
    std::jthread a(write, "first"), b(write, "second");
    MUST(runtime.jobs().parallelFor(count, [exchange](std::size_t) {
        MUST(exchange.add("total", 1));
    }));
    a.join();
    b.join();
    CHECK(MUST(exchange.add("total", 0)) == 3 * count);
    for (std::size_t i = 0; i < count; ++i)
        CHECK(MUST(exchange.take("first")) == std::to_string(i));
    std::array<std::atomic_int, count> seen{};
    MUST(runtime.jobs().parallelFor(count, [&](std::size_t) {
        auto message = MUST(exchange.take("second"));
        auto index = std::strtoul(message.c_str(), nullptr, 10);
        CHECK(index < seen.size() && seen[index].fetch_add(1) == 0);
    }));
    CHECK_ERROR(exchange.take("second"));
}

void shutdown() {
    Shared retained;
    std::jthread writer;
    std::latch started{1};
    {
        auto runtime = MUST(Runtime::create({.workers = 1, .headless = true}));
        retained = runtime.shared();
        writer = std::jthread([exchange = retained, &started] {
            MUST(exchange.set("status", "active"));
            started.count_down();
            while (exchange.set("status", "active")) std::this_thread::yield();
            CHECK_ERROR(exchange.add("counter", 1));
        });
        started.wait();
    }
    writer.join();
    CHECK_ERROR(retained.get("status"));
    CHECK_ERROR(retained.push("status", "late"));
}

void scripts(const char* resources, const char* lua) {
    const std::filesystem::path root = "shared-data";
    auto runtime = MUST(Runtime::create({.workers = 4, .assetRoot = root, .headless = true}));
    MUST(runtime.loadModule(resources));
    MUST(runtime.loadModule(lua));
    MUST(writeDocumentFile(root / "shared.lua", R"(
        local mailbox = Engine.shared()
        function Update()
            assert(mailbox.get("input") == "ready")
            assert(mailbox.add("ticks", 1) >= 1)
            assert(mailbox.push("out", self.name))
            local missing, reason = mailbox.take("missing")
            assert(missing == nil and type(reason) == "string")
            assert(not mailbox.add("ticks", 0.5))
        end
    )"));
    constexpr int count = 64;
    for (int i = 0; i < count; ++i) {
        auto* object = MUST(runtime.createObject(std::to_string(i)));
        MUST(object->addBehaviour("Lua", "shared.lua"));
    }
    auto exchange = runtime.shared();
    MUST(exchange.set("input", "ready"));
    std::jthread worker([exchange] {
        for (int i = 0; i < count; ++i) MUST(exchange.add("ticks", 1));
    });
    for (int frame = 0; frame < 4; ++frame) {
        MUST(runtime.tick(0.1f));
        std::array<bool, count> seen{};
        for (int i = 0; i < count; ++i) {
            auto message = MUST(exchange.take("out"));
            auto index = std::strtoul(message.c_str(), nullptr, 10);
            CHECK(index < seen.size() && !std::exchange(seen[index], true));
        }
        CHECK_ERROR(exchange.take("out"));
    }
    worker.join();
    CHECK(MUST(exchange.add("ticks", 0)) == 5 * count);
}
}

int main(int argc, char** argv) {
    CHECK(argc == 1 || argc == 3);
    basic();
    producers();
    shutdown();
    if (argc == 3) scripts(argv[1], argv[2]);
}
