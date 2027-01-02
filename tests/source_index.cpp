#include "Check.hpp"
#include <Alpha/Engine/SourceIndex.hpp>
#include <Alpha/Engine/ComponentRef.hpp>
#include <array>
#include <cstdint>

using namespace Alpha::Engine;

namespace {
struct Actor { unsigned id; };
constexpr Actor ordered[]{{123}, {124}, {125}};
constexpr Actor tiny[]{{7124}, {12}};
constexpr unsigned gap[]{5, 1, 4, 2, 9, 3, 10, 8};
constexpr unsigned hashed[]{1, 2, 3, 4, 5, 6, 7, 88};
constexpr unsigned collisions[]{1, 17, 2, 3, 5, 6, 7, 9};
constexpr unsigned clustered[]{2048, 128, 4096, 256, 512, 384, 640, 768};
constexpr unsigned last[]{~0u - 1, ~0u};
constexpr unsigned nearEnd[]{~0u - 1, ~0u - 2, ~0u, ~0u - 4, ~0u - 3, ~0u - 6, ~0u - 5, ~0u - 7};

static_assert(staticSourceSlot<tiny>(12) == 1);
static_assert(staticSourceSlot<tiny>(99) == 2);
static_assert(makeSourceIndex<ordered>().kind == SourceLookup::Ordered && makeSourceIndex<ordered>().bytes == 0);
static_assert(makeSourceIndex<tiny>().kind == SourceLookup::Linear && !makeSourceIndex<tiny>().view());
static_assert(makeSourceIndex<gap>().kind == SourceLookup::Direct && makeSourceIndex<gap>().bytes == 10);
static_assert(makeSourceIndex<hashed>().kind == SourceLookup::Hash);
static_assert(makeSourceIndex<collisions>().kind == SourceLookup::Hash);
static_assert(makeSourceIndex<clustered>().kind == SourceLookup::Sorted);
static_assert(makeSourceIndex<nearEnd>().find(~0u) == 2);
static_assert(makeSourceIndex<nearEnd>().find(0) == 8);
static_assert(makeSourceIndex<last>().find(1) == 2);
static_assert(sizeof(ComponentRef<Actor>) == sizeof(unsigned));
static_assert(SceneReference<ComponentRef<Actor>> && !SceneReference<Actor>);

template<unsigned N>
struct Reversed {
    unsigned ids[N];
    consteval Reversed() : ids{} {
        for (unsigned i = 0; i < N; ++i) ids[i] = N - i;
    }
};
constexpr Reversed<255> narrow;
constexpr Reversed<256> wide;
static_assert(makeSourceIndex<narrow.ids>().bytes == 255);
static_assert(makeSourceIndex<wide.ids>().bytes == 512);
static_assert(makeSourceIndex<wide.ids>().find(1) == 255);

template<auto& entries> void compare() {
    constexpr auto index = makeSourceIndex<entries>();
    const auto resolve = index.view();
    auto check = [&](unsigned id) {
        unsigned expected = index.size;
        for (unsigned i = 0; i < index.size; ++i)
            if (source_detail::idAt<entries>(i) == id) { expected = i; break; }
        CHECK(index.find(id) == expected);
        if (resolve) CHECK(resolve(id) == expected);
    };
    for (unsigned id = 0; id < 8192; ++id) check(id);
    for (unsigned i = 0; i < index.size; ++i) check(source_detail::idAt<entries>(i));
    check(~0u);
}
}

int main() {
    compare<ordered>();
    compare<tiny>();
    compare<gap>();
    compare<hashed>();
    compare<collisions>();
    compare<clustered>();
    compare<nearEnd>();
    compare<last>();
    compare<narrow.ids>();
    compare<wide.ids>();
}
