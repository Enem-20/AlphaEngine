#include "Check.hpp"
#include <Alpha/Engine/FrameProfiler.hpp>

using namespace Alpha::Engine;
using namespace std::chrono_literals;

int main() {
    Net::Metrics sample{.sentBytes=4096, .receivedBytes=2048, .peers=2, .rttMs=40, .rttSamples=1};
    Net::Profile rates;
    const std::chrono::steady_clock::time_point start{};
    CHECK(rates.sample(sample, start));
    sample.sentBytes += 1024;
    CHECK(!rates.sample(sample, start + 100ms));
    CHECK(!rates.perSecond.sentKiB);
    sample.receivedBytes += 4096;
    CHECK(!rates.sample(sample, start + 250ms));
    CHECK(rates.perSecond.sentKiB == 4 && rates.perSecond.receivedKiB == 16);
    rates.expire(start + 500ms);
    CHECK(rates.active());
    sample.receivedBytes = 0;
    CHECK(rates.sample(sample, start + 501ms));
    CHECK(!rates.perSecond.sentKiB && !rates.perSecond.receivedKiB);
    rates.expire(start + 1501ms);
    CHECK(!rates.active());

    struct Host { FrameProfiler* profiler_{}; } host;
    FrameProfiler profile;
    auto tick = [&] {
        auto capture = profile.frame(host);
        FrameProfiler::network(host, {});
        FrameProfiler::network(host, sample);
    };
    tick();
    CHECK(!profile.network().active());
    profile.record(true);
    tick();
    CHECK(profile.network().latest().peers == 2);
    CHECK(profile.latencyHistory().count == 1 && profile.latencyHistory().p95() == 40);
    { auto capture = profile.frame(host); }
    CHECK(profile.network().active() && profile.latencyHistory().count == 1);
    tick(); // No response arrived. Do not bias the percentile by repeating an old sample.
    CHECK(profile.latencyHistory().count == 1);
    ++sample.reconnects;
    sample.rttMs = 0;
    tick();
    CHECK(profile.latencyHistory().count == 1 && profile.latencyHistory().p95() == 0);
    {
        auto capture = profile.frame(host);
        FrameProfiler::network(host, {});
        profile.record(false);
    }
    CHECK(profile.network().latest().peers == 2);
    profile.record(true);
    {
        auto capture = profile.frame(host);
        FrameProfiler::network(host, sample);
        profile.clear();
    }
    CHECK(!profile.network().active() && profile.latencyHistory().count == 0 && !host.profiler_);
}
