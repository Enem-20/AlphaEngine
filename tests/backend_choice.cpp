#include "Check.hpp"
#include "BackendChoice.hpp"

using namespace Alpha::Engine;

template<GraphicsBackend Kind>
struct Driver {
    static constexpr bool usesSpirv = Kind == GraphicsBackend::Vulkan;
    static bool accepts(GraphicsBackend requested) { return requested == Kind; }
    static inline unsigned attempts{};
    static inline bool available{};
    static inline unsigned target{};
    Status open(const Host&, unsigned output = 0) {
        target = output;
        ++attempts;
        if (!available) return fail("offline");
        return {};
    }
    GraphicsInfo info() const noexcept { return {.backend = Kind}; }
    bool suspendForReload() requires usesSpirv { return true; }
};

int main() {
    using First = Driver<GraphicsBackend::Vulkan>;
    using Second = Driver<GraphicsBackend::OpenGL>;
    Render::BackendChoice<First, Second> choice;
    Host host{};
    Second::available = true;
    MUST(choice.open(host));
    CHECK(choice.info().backend == GraphicsBackend::OpenGL && !choice.usesSpirv());
    CHECK(!choice.suspend() && First::attempts == 1 && Second::attempts == 1);
    host.graphics.backend = GraphicsBackend::Vulkan;
    CHECK_ERROR(choice.open(host));
    CHECK(Second::attempts == 1 && choice.info().backend == GraphicsBackend::None);
    First::available = true;
    MUST(choice.open(host));
    CHECK(choice.usesSpirv() && choice.suspend());
    CHECK(choice.info().backend == GraphicsBackend::None);
    First::available = false;
    CHECK_ERROR(choice.resume(host));
    First::available = true;
    MUST(choice.resume(host));
    CHECK(choice.info().backend == GraphicsBackend::Vulkan && choice.usesSpirv());
    MUST(choice.open(host, 41u));
    CHECK(First::target == 41 && choice.suspend());
    MUST(choice.resume(host, 42u));
    CHECK(First::target == 42 && Second::target == 0);
}
