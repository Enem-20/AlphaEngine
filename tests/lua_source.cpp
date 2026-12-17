#include "Check.hpp"
#include "Source.hpp"
#include <Alpha/Engine/Jobs.hpp>

#include <array>
#include <atomic>

using namespace Alpha::Engine;

struct Provider {
    std::atomic_uint reads{};
    std::uint64_t epoch{1}, version{1};
    std::string bytes = "return 1";

    Host host{
        .context = this,
        .readResource = [](void* ptr, const char*, Receive receive, void* user) noexcept {
            auto& provider = *static_cast<Provider*>(ptr);
            ++provider.reads;
            if (!provider.version) return false;
            receive(user, provider.bytes.data(), provider.bytes.size(), provider.version);
            return true;
        },
        .assetEpoch = [](void* ptr) noexcept { return static_cast<Provider*>(ptr)->epoch; }
    };
};

int main() {
    auto jobs = MUST(Jobs::create(4));
    Provider provider, other;
    std::array<std::unique_ptr<LuaBindings::Source>, 256> scripts;
    for (auto& script : scripts)
        script = std::make_unique<LuaBindings::Source>(provider.host, "move.lua");

    auto tick = [&](bool changed, unsigned expectedReads) {
        MUST(jobs.parallelFor(scripts.size(), [&](std::size_t i) {
            auto result = scripts[i]->read();
            CHECK(bool(result) == bool(provider.version));
            if (result) {
                CHECK(bool(*result) == changed);
                if (changed) CHECK(**result == provider.bytes);
            }
        }));
        CHECK(provider.reads == expectedReads);
    };
    tick(true, 1);
    tick(false, 1);
    ++provider.epoch;
    tick(false, 2);
    provider.version = 2;
    provider.bytes = "return 2";
    ++provider.epoch;
    tick(true, 3);
    tick(false, 3);
    provider.version = 0;
    ++provider.epoch;
    tick(false, 4);
    provider.version = 3;
    ++provider.epoch;
    tick(true, 5);

    LuaBindings::Source isolated(other.host, "move.lua");
    auto result = isolated.read();
    CHECK(result && *result && **result == other.bytes && other.reads == 1);
    provider.bytes = "return 4";
    ++provider.version;
    LuaBindings::Source restored(provider.host, "move.lua");
    auto snapshot = restored.read(true);
    CHECK(snapshot && *snapshot && **snapshot == provider.bytes);
    tick(true, 6);
}
