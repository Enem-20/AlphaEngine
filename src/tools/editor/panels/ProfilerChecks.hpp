#pragma once

#include "ProfileExport.hpp"
#include "ProfileAnalysis.hpp"
#include "ProfileBuild.hpp"
#include "ProfileBudget.hpp"
#include <Alpha/Engine/RemoteProfiler.hpp>
#include <Alpha/Engine/FrameProfiler.hpp>
#include <Alpha/Engine/Runtime.hpp>
#include <new>
#include <thread>

namespace Editor {
inline Alpha::Engine::Status checkProfileAnalysis() {
    using namespace Alpha::Engine;
    const auto build = ProfileBuild::parse(
        "0\t900\t1\tCMakeFiles/demo.dir/a.cpp.o\ta\n"
        "0\t50\t2\tCMakeFiles/demo.dir/a.cpp.o\tb\r\n"
        "1\t101\t3\tsecond file.obj\tca\n"
        "101\t300\t4\tbin/Game\t2\n"
        "300\t380\t0\tlib/engine.so.2\t2\n"
        "100\t110\t1\tlib/core.a\t2\n"
        "20\t10\t1\tinvalid.o\t2\n"
        "1\t3\t2\tCMakeFiles/GameAssets\t2\n"
        "1\t201\t5\tincomplete.o");
    if (build.objects != 2 || build.compileMs != 150 || build.links != 2 || build.linkMs != 279 ||
        build.archives != 1 || build.archiveMs != 10 || build.skipped != 2 ||
        build.slowest.size() != 5 || build.slowest[0].output != "bin/Game" || build.slowest[1].ms != 100)
        return fail("Ninja profiler counted stale outputs or incomplete records");
    auto commands = std::string("partial record\n");
    for (unsigned i = 1; i <= 140; ++i)
        commands += "0\t" + std::to_string(i) + "\t1\t" + std::to_string(i) + ".o\t1\n";
    auto tail = ProfileBuild::parse(commands, true);
    if (!tail.limited || tail.objects != 140 || tail.slowest.size() != ProfileBuild::displayLimit ||
        tail.slowest.front().ms != 140 || tail.slowest.back().ms != 13 || tail.skipped)
        return fail("Ninja profiling did not bound displayed records or sort longest first");
    using P = ProfileAnalysis::Page;
    using S = ProfileAnalysis::Stat;
    auto read = [](std::string_view text) -> Result<ProfileAnalysis::Capture> {
        auto doc = Alpha::Json::Codec{}.parse(text);
        if (!doc) return fail(doc.error());
        return ProfileReader::capture(*doc);
    };
    auto a = read(R"({"schema":1,"scope":"server","scene":"A","frames":[
        {"ms":12,"allocationBytes":4096,"zones":[
            {"phase":"Render","name":"Lights","selfMs":2,"selfBytes":512,"selfCalls":1},
            {"phase":"Render","name":"Lights","selfMs":3,"selfBytes":1024,"selfCalls":2},
            {"phase":"Setup","name":"Lights","selfMs":1}]},
        {"ms":8,"zones":[{"phase":"Render","name":"Lights","selfMs":4}]},
        {"ms":6,"zones":[]}],
        "jobs":{"workers":2,"participants":2,"grain":32,"adaptive":false},
        "memory":{"graphicsSource":"tracked","graphicsMiB":[1.5,2],"texturesBytes":524288},
        "gpu":{"ms":[6],"passesMs":{"shadow":[0.25]}}})");
    auto b = read(R"({"schema":1,"scope":"server","scene":"A","frames":[
        {"ms":10,"omitted":1,"jobs":{"workers":2,"queued":3},
            "zones":[{"phase":"Render","name":"Lights","selfMs":6},
                     {"phase":"Render","name":"New","selfMs":1}]}],
        "memory":{"graphicsSource":"driver","graphicsMiB":[3]}})");
    if (!a || !b || a->frames != 3 || a->scope != "server" || a->scene != "A" || !b->incomplete)
        return fail("Profiler lost process, scene or partial capture information");
    if (!ProfileBudget::check(*a, *a) || ProfileBudget::check(*a, *b))
        return fail("Incomplete profile passed regression checks");
    auto threshold = Alpha::Json::Codec{}.parse(R"({"page":"cpu","stat":"peak","maximum":11,"minimumSamples":3})");
    if (!threshold) return fail(threshold.error());
    auto rule = ProfileBudget::parse(*threshold);
    if (!rule || rule->evaluate(*a,*a)) return fail("CPU regression passed its absolute budget");
    rule->maximum = 12;
    if (!rule->evaluate(*a,*a)) return fail("Exact CPU budget was rejected");
    auto wrong = Alpha::Json::Codec{}.parse(R"({"page":"cpu","maximun":12})");
    if (!wrong || ProfileBudget::parse(*wrong)) return fail("Unknown performance rule ignored");
    auto metric = [&](P page, const char* phase, const char* name) {
        const auto found = a->metrics.find({page, phase, name});
        return found == a->metrics.end() ? ProfileAnalysis::Summary{} : found->second;
    };
    const auto cpu = metric(P::CPU, "Render", "Lights");
    if (cpu.samples != 2 || cpu[S::Median] != 4 || cpu[S::P95] != 5 || cpu[S::Peak] != 5 ||
        metric(P::CPU, "", "Frame")[S::Median] != 8 || metric(P::CPU, "Setup", "Lights")[S::P99] != 1 ||
        metric(P::Bytes, "Render", "Lights")[S::Peak] != 1.5 || metric(P::Calls, "Render", "Lights")[S::Peak] != 3 ||
        metric(P::Memory, "Snapshot", "textures")[S::Median] != .5 || metric(P::GPU, "Pass", "shadow")[S::P95] != .25 ||
        metric(P::Jobs, "Snapshot", "workers")[S::Peak] != 2 || !metric(P::Jobs, "Snapshot", "adaptive").samples)
        return fail("Profile summary lost repeated calls, independent series or sample units");
    auto changes = ProfileAnalysis::compare(*a, *b, P::CPU, S::P95, false, 5);
    if (changes.size() != 4 || changes[0].key.name != "Lights" || changes[0].delta(S::P95) != 1 ||
        changes[1].delta(S::P95) != -2 || changes[2].paired() || changes[3].paired() ||
        ProfileAnalysis::compare(*a, *b, P::CPU, S::P95, true, 5).size() != 1 ||
        !ProfileAnalysis::compare(*a, *b, P::CPU, S::P95, true, 20).empty() ||
        !ProfileAnalysis::compare(*a, *b, P::Memory, S::P95, true, 0).empty())
        return fail("Profiler compared incompatible samples or reported a missing measurement as zero");
    for (auto text : {R"({"schema":2,"scope":"x","frames":[{"ms":1}]})",
                      R"({"schema":1,"scope":"x","frames":[]})",
                      R"({"schema":1,"scope":"x","frames":[{"ms":-1}]})",
                      R"({"schema":1,"scope":"x","frames":[{"ms":1,"zones":[{}]}]})",
                      R"({"schema":1,"scope":"x","frames":[{"ms":1}],"gpu":{"ms":[false]}})"})
        if (read(text)) return fail("Accepted malformed profiler capture");
    return {};
}

inline Alpha::Engine::Status checkProfileTimeline(const std::filesystem::path& output) {
    using namespace Alpha::Engine;
    if (auto status = checkProfileAnalysis(); !status) return status;
    struct Source {
        FrameProfiler* profiler_{};
        struct Services {
            RuntimeProfile channel;
            Services& device() { return *this; }
            RuntimeProfile* profile() { return &channel; }
        } services_;
    } source;
    {
        RemoteProfiler client;
        if (client.connect({0x0a000001, 41736})) return fail("Plain profiling permitted an external address");
        RemoteFrame invalid;
        invalid.sequence = 1;
        invalid.count = RemoteFrame::capacity + 1;
        if (invalid.valid()) return fail("Remote profiler accepted oversized zone array");
        FrameRecorder network;
        {
            auto frame = network.frame(source);
            FrameProfiler::network(source, {.rttMs=23, .rttSamples=1, .simulatedDrops=4});
            FrameProfiler::componentTraffic(source)->add(1,"Transform",2048,1024);
        }
        auto bytes = network.json("network");
        if (!bytes) return fail(bytes.error());
        auto profile = ProfileReader::parse(*bytes);
        using P = ProfileAnalysis::Page;
        if (!profile || !profile->metrics.contains({P::Network,"Latency","RTT ms"}) ||
            profile->metrics[{P::Network,"Out KiB","Transform"}].values[0] != 2)
            return fail("Profile export lost network traffic");
    }
    {
        FrameRecorder recorder;
        for (unsigned i = 0; i <= FrameProfiler::window; ++i) {
            auto frame = recorder.frame(source);
            auto zone = FrameProfiler::zone(source, "Game", "Standalone");
        }
        auto text = recorder.json("mobile", "Test");
        if (!text || recorder.count() != FrameProfiler::window) return fail("Standalone recording failed");
        auto imported = ProfileImport::inspect(*text, false);
        if (!imported || imported->preview.scope != "mobile" || imported->preview.scene != "Test" ||
            imported->preview.frames != FrameProfiler::window ||
            !imported->preview.metrics.contains({ProfileAnalysis::Page::CPU, "Game", "Standalone"}) ||
            imported->preview.metrics.contains({ProfileAnalysis::Page::Bytes, {}, "Frame"}))
            return fail("Remote profile lost frame data or invented allocation measurements");
        if (ProfileImport::inspect(*text, true) || ProfileImport::inspect("relative.json", true) ||
            ProfileImport::inspect("//server/path/profile.json", true) || ProfileImport::inspect("{}", false))
            return fail("Profile import accepted an invalid source");
        auto saved = imported->save(output.parent_path());
        if (!saved) return fail(saved.error());
        const auto copy = output.parent_path() / "profiles" / *saved;
        std::error_code ec;
        const auto file = std::filesystem::absolute(copy, ec).u8string();
        auto remote = ProfileImport::inspect({file.begin(), file.end()}, true);
        std::filesystem::remove(copy, ec);
        if (!remote || ec || remote->bytes != *text) return fail("Imported profile changed on disk");
        recorder.reset();
        if (recorder.count() || recorder.json()) return fail("Empty standalone capture exported stale frames");
    }
    ProfileTimeline timeline;
    FrameProfiler profiler;
#if ALPHA_PROFILE_ALLOCATIONS && ALPHA_EDITOR && !ALPHA_PLAY_MODULE
    if (!ProfileHeap::start()) return fail("Cannot start editor heap watch");
    profiler.record(true);
    void* held{};
    {
        auto frame = profiler.frame(source);
        auto zone = FrameProfiler::zone(source, "Heap", "Survivor");
        held = ::operator new(1234);
        ::operator delete[](::operator new[](100, std::align_val_t(64)), std::align_val_t(64));
    }
    profiler.record(false);
    timeline.observe(profiler);
    const auto heldBefore = ProfileHeap::totals();
    ProfileGrowth growth;
    growth.mark({});
    auto checkpoint = ProfileHeap::snapshot();
    growth.mark(checkpoint);
    if (growth.rows.size() != 1 || growth.rows.front().growth != 1234 || growth.rows.front().streak != 1)
        return fail("Heap checkpoint lost a growing zone");
    growth.mark(checkpoint);
    if (growth.rows.front().streak) return fail("A retained cache kept growing without new allocations");
    auto document = ProfileExport::document(timeline, profiler);
    std::thread release([held] { ::operator delete(held); });
    release.join();
    const auto heldAfter = ProfileHeap::totals();
    growth.mark(ProfileHeap::snapshot());
    ProfileHeap::stop();
    if (!growth.rows.empty()) return fail("Released requests remain in leak diagnostics");
    if (heldBefore.calls != 1 || heldBefore.bytes != 1234 || heldAfter.calls || heldAfter.bytes || !document)
        return fail("Editor heap watcher lost a retained request or missed cross-thread delete");
    auto snapshot = ProfileReader::capture(*document);
    if (!snapshot || !snapshot->metrics.contains({ProfileAnalysis::Page::Heap, "Heap", "Survivor"}))
        return fail("Editor heap snapshot lost owner labels");
    timeline.clear();
    profiler.clear();
#endif
    if (timeline.observe(profiler) || timeline.count() || ProfileExport::save(output, timeline, profiler))
        return fail("Empty timeline created a capture");
    profiler.record(true);
    for (unsigned i = 0; i < FrameProfiler::window + 2; ++i) {
        {
            auto frame = profiler.frame(source);
            auto zone = FrameProfiler::zone(source, "Tests", i == 2 ? "First" : "Other");
            FrameProfiler::allocation(100 + i);
            if (i == 0) {
                auto request = GpuProfile::request(&source.services_.channel.gpu);
                request.publishMemory({.textures = 1048576});
                request.publish(GpuTimings{.total = 2000000, .ns = {0, 0, 2000000}, .breakdown = true});
            }
        }
        timeline.observe(profiler);
        timeline.observe(profiler);
    }
    if (timeline.count() != FrameProfiler::window || timeline.number(0) != 3 ||
        std::string_view(timeline[0].entries[0].name) != "First" || timeline[0].allocations.bytes != 102)
        return fail("Timeline lost frame identity or duplicated a result after wrapping");
    for (unsigned i = 0; i < timeline.count(); ++i)
        if (timeline[i].ms != profiler.history()[i] || timeline[i].ms > timeline[timeline.peak()].ms)
            return fail("Timeline chart and selected snapshot disagree");
    timeline.cycleBudget();
    timeline.cycleBudget();
    timeline.arm(true);
    {
        auto frame = profiler.frame(source);
        // Truncated UTF-8 at the edge of a bounded label must still export.
        auto zone = FrameProfiler::zone(source, "Tests", std::string(54, 'x') + "Я");
        std::this_thread::sleep_for(std::chrono::milliseconds(9));
    }
    if (timeline.hz() != 144 || !timeline.observe(profiler) || timeline.armed() || profiler.recording() ||
        !timeline.late() || timeline.selected() + 1 != timeline.count())
        return fail("Frame budget trigger did not stop on the offending frame");
    timeline.select(0);
    if (auto status = ProfileExport::save(output, timeline, profiler); !status) return status;
    if (ProfileExport::save(output, timeline, profiler)) return fail("Profile export replaced an existing file");
    auto raw = readDocumentFile(output);
    auto imported = ProfileReader::load(output);
    std::error_code ec;
    std::filesystem::remove(output, ec);
    if (!raw || ec) return fail("Cannot verify profile export");
    if (!imported || imported->frames != FrameProfiler::window ||
        !imported->metrics.contains({ProfileAnalysis::Page::GPU, "Pass", "geometry"}) ||
        !imported->metrics.contains({ProfileAnalysis::Page::Memory, "Snapshot", "textures"}))
        return fail("Cannot compare a saved timeline after reloading its file");
    auto data = Alpha::Json::Codec{}.parse(*raw);
    if (!data) return fail(data.error());
    auto length = [](const Alpha::Json::Value* value) {
        const auto* items = value ? value->getIf<Alpha::Json::Array>() : nullptr;
        return items ? items->size() : 0;
    };
    const auto* gpu = data->find("gpu");
    const auto* passes = gpu ? gpu->find("passesMs") : nullptr;
    const auto* memory = data->find("memory");
    const auto* selection = data->find("selectedFrame");
    if (!selection || *selection != Alpha::Json::Value(4) || length(data->find("frames")) != FrameProfiler::window ||
        !gpu || length(gpu->find("ms")) != 1 || !passes || length(passes->find("geometry")) != 1 ||
        !memory || length(memory->find("graphicsMiB")) != 1 || memory->find("driverUsageBytes"))
        return fail("Profile export lost selection or repeated asynchronous samples");
    timeline.clear();
    profiler.clear();
    if (timeline.count() || timeline.total() || timeline.selected() || timeline.hz() != 144)
        return fail("Clearing the timeline did not preserve the chosen budget");
    return {};
}

inline Alpha::Engine::Status checkProfiler(Alpha::Engine::Runtime& runtime) {
    using namespace Alpha::Engine;
    GpuProfile channel;
    const auto first = channel.begin(0);
    const auto pending = GpuProfile::request(&channel);
    if (channel.finish() || GpuProfile::request(&channel)) return fail("GPU timer active outside capture");
    pending.publish(1250000);
    channel.begin(first);
    if (channel.finish() != 1250000) return fail("GPU timer lost delayed result");
    channel.begin(0);
    pending.publish(2000000);
    if (channel.finish()) return fail("GPU sample leaked from previous session");
    const auto session = channel.begin(0, true);
    auto memoryRequest = GpuProfile::request(&channel);
    channel.finish();
    memoryRequest.publishMemory({.textures = 8192, .meshes = 123});
    channel.begin(session);
    auto memory = channel.takeMemory();
    if (!memory || memory->tracked() != 8315 || channel.takeMemory()) return fail("Lost delayed memory sample");
    auto skipped = GpuProfile::request(&channel);
    skipped.publishMemory({.textures = 1024});
    if (skipped.sampleMemory || channel.takeMemory()) return fail("GPU sampler ignored the capture cadence");
    channel.finish();
    channel.begin(0);
    memoryRequest.publishMemory({.usage = 100, .budget = 256});
    if (channel.takeMemory()) return fail("GPU memory sample leaked across sessions");
    channel.finish();
    FrameProfiler::Memory readings;
    readings.update(GpuMemory{.textures = 524288, .cachedTextures = 524288, .meshes = 2097152, .targets = 1048576});
    if (readings.graphicsMiB[0] != 4) return fail("Incorrect GPU resource sum");
    readings.update(GpuMemory{.usage = 10485760, .budget = 33554432, .textures = 1048576});
    if (readings.graphicsMiB.count != 1 || readings.graphicsMiB[0] != 10)
        return fail("Mixed driver estimate with tracked resources");
    FrameProfiler::History times;
    if (times.p95() != 0) return fail("Empty profiler history reported a duration");
    for (unsigned i = 1; i <= FrameProfiler::window; ++i) times.push(float(i));
    if (times.p95() != 114 || times.percentile(50) != 60 || times.percentile(99) != 119 || times[0] != 1)
        return fail("Profiler percentile is not the nearest rank");
    times.push(121);
    if (times.count != 120 || times[0] != 2 || times[119] != 121 || times.p95() != 115)
        return fail("Profiler history did not evict the oldest frame");
    FrameProfiler profiler;
    auto capture = [&] {
        auto frame = profiler.frame(runtime, 1048576);
        auto outer = FrameProfiler::zone(runtime, "Simulation", "Update");
#if ALPHA_PROFILE_ALLOCATIONS
        ::operator delete(::operator new(31));
#else
        FrameProfiler::allocation(31);
#endif
        char name[] = "Movement";
        auto inner = FrameProfiler::zone(runtime, "Physics", name);
#if ALPHA_PROFILE_ALLOCATIONS
        auto* payload = ::operator new[](512, std::align_val_t(64), std::nothrow);
        ::operator delete[](payload, std::align_val_t(64));
#else
        FrameProfiler::allocation(512);
#endif
        name[0] = 'X';
    };
    capture();
    if (profiler.history().count) return fail("Profiler recorded without opt-in");
    profiler.record(true);
    capture();
    const auto& result = profiler.latest();
    const auto& rss = profiler.memory().process;
    if (rss.peak < rss.resident || profiler.memory().residentMiB.count != unsigned(rss.resident != 0))
        return fail("Invalid RSS sample");
    if (result.sizes[0].calls < 1 || result.sizes[2].bytes < 512 || result.largest < 512)
        return fail("Missing allocation sizes");
    if (result.count != 2 || result.dropped || result.peakResidentBytes != 1048576 ||
        std::string_view(result.entries[1].name) != "Movement" || std::string_view(result.entries[1].phase) != "Physics" ||
        result.entries[0].ms < 0 || result.entries[1].ms < 0 ||
        result.entries[0].ms + result.entries[1].ms > result.ms + .001f)
        return fail("Profiler lost nested timings, memory or module names");
    if (result.allocations.calls != 2 || result.allocations.bytes != 543 ||
        result.entries[0].allocations.bytes != 31 || result.entries[1].allocations.bytes != 512 ||
        profiler.allocationHistory().p95() != 543.f / 1024 || profiler.systemHistory(1).p95() != result.entries[1].ms)
        return fail("Profiler assigned nested C++ allocations or system timings incorrectly");
    profiler.record(false);
    capture();
    if (profiler.history().count != 1) return fail("Paused profiler changed the history");
    profiler.record(true);
    {
        auto frame = profiler.frame(runtime);
        for (unsigned i = 0; i < FrameProfiler::limit + 3; ++i) {
            auto item = FrameProfiler::zone(runtime, "Input", "Overflow");
        }
    }
    if (profiler.latest().count != FrameProfiler::limit || profiler.latest().dropped != 3)
        return fail("Profiler lost the count of omitted samples");
    if (profiler.systemHistory(1).count != 1 || profiler.latest().allocations.calls)
        return fail("Profiler did not reset system history or frame allocations");
    {
        auto frame = profiler.frame(runtime);
        profiler.clear();
    }
    if (profiler.history().count || profiler.latest().count || profiler.allocationHistory().count ||
        profiler.gpuHistory().count || profiler.memory().residentMiB.count || profiler.memory().hasGraphics ||
        !profiler.recording())
        return fail("Clearing the profiler changed the recording state");
    return {};
}
}
