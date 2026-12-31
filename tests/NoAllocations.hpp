#pragma once

#include "Check.hpp"
#if ALPHA_PROFILE_ALLOCATIONS
#include <Alpha/Engine/FrameProfiler.hpp>
#include <new>
#endif

namespace test {
// Count calls to the executable's C++ allocation operators on this thread.
// Callers create resources and warm up their caches before entering the scope.
template<class Work> void withoutAllocations(Work work) {
#if ALPHA_PROFILE_ALLOCATIONS
    using namespace Alpha::Engine;
    struct Context { FrameProfiler* profiler_{}; } context;
    FrameProfiler profiler;
    profiler.record(true);
    {
        auto frame = profiler.frame(context);
        ::operator delete(::operator new(31));
    }
    CHECK(profiler.latest().allocations.calls > 0);
    {
        auto frame = profiler.frame(context);
        work();
    }
    CHECK(profiler.latest().allocations.calls == 0);
#else
    work();
#endif
}
}
