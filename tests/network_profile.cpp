#include "Check.hpp"
#include <Alpha/Engine/FrameProfiler.hpp>
#include <Alpha/Engine/NetworkMonitor.hpp>

using namespace Alpha::Engine;
using namespace std::chrono_literals;

static void monitor() {
    using Monitor = Net::Monitor;
    char bytes[Monitor::capacity];
    Net::Profile source, result;
    CHECK(Monitor::write(source, bytes).empty());
    const Net::Metrics sample{.sentBytes = ~std::uint64_t{}, .receivedBytes = 35, .peers = 3, .rttMs = 12.25f,
                              .fragmentsReceived = 7, .retries = 9};
    source.sample(sample, {});
    source.perSecond = {3.5f, 8.25f};
    source.traffic.add(6, "Движение", 7, 123);
    for (unsigned i = 7; i < 25; ++i) source.traffic.add(i, "Stats", i, i + 1);
    CHECK(Monitor::write(source, std::span{bytes, 40}).empty());
    auto line = std::string(Monitor::write(source, bytes));
    CHECK(line.starts_with(Monitor::prefix));
    CHECK(Monitor::parse(line + "\r\n", result));
    CHECK(result.active() && result.latest().sentBytes == sample.sentBytes && result.latest().retries == 9);
    CHECK(result.perSecond.sentKiB == 3.5f && result.perSecond.receivedKiB == 8.25f);
    CHECK(result.traffic.entries().size() == 16 && result.traffic.entries().back().sentBytes == 90);
    CHECK(std::string_view(result.traffic.entries()[0].name) == "Движение");
    CHECK(!Monitor::parse(line.substr(0, line.size() - 2), result));
    CHECK(!Monitor::parse(line + std::string(Monitor::capacity, '0'), result));
    line.back() = line.back() == '0' ? '1' : '0';
    CHECK(!Monitor::parse(line, result));
    CHECK(!Monitor::parse(Monitor::ready, result));
    CHECK(result.active() && result.latest().peers == 3 && result.traffic.entries().size() == 16);
}

int main() {
    monitor();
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
