#include "Check.hpp"
#include <Alpha/Engine/Runtime.hpp>

#include <array>

using namespace Alpha::Engine;

int main(int argc, char** argv) {
    CHECK(argc == 4);
    const std::filesystem::path root = "lua-sync-assets";
    std::error_code error;
    std::filesystem::create_directories(root, error);
    CHECK(!error);
    MUST(writeDocumentFile(root / "increment.lua", R"(
        local counter = Engine.counter()
        function Update()
            local ok, message = pcall(cpp.reject)
            assert(not ok and message == "rejected")
            self.setPosition(cpp.next(), cpp.Counter.next(), Engine.next())
            self.setScale(counter.next(), 1, 1)
        end
    )"));
    auto runtime = MUST(Runtime::create({.workers = 4, .assetRoot = root, .headless = true}));
    for (int i = 1; i < argc; ++i) MUST(runtime.loadModule(argv[i]));
    std::array<GameObject*, 96> objects{};
    for (auto& obj : objects) {
        obj = MUST(runtime.createObject("counter"));
        MUST(obj->addBehaviour("Lua", "increment.lua"));
    }
    constexpr auto tickets = 4 * objects.size();
    for (int frame = 0; frame < 4; ++frame) {
        MUST(runtime.tick(0.01f));
        std::array<bool, tickets> seen{};
        for (const auto* obj : objects) {
            const auto& p = obj->transform().position;
            for (const float value : {p.x, p.y, p.z, obj->transform().scale.x}) {
                const auto index = static_cast<std::size_t>(value) - frame * tickets - 1;
                CHECK(index < tickets && !seen[index]);
                seen[index] = true;
            }
        }
    }
}
