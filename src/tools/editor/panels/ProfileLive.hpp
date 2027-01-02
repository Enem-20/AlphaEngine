#pragma once

#include "ProfileAnalysis.hpp"
#include "Surface.hpp"
#include <Alpha/Engine/RemoteProfiler.hpp>
#include <cstdio>
#include <cstdlib>

namespace Editor {
class ProfileLive {
    using Clock = std::chrono::steady_clock;
    using Packet = Alpha::Engine::RemoteFrame;
    using Profiler = Alpha::Engine::FrameProfiler;
    Alpha::Engine::ProfileReceiver receiver_;
    std::array<Packet, Profiler::window> ring_{};
    Profiler::History cpu_;
    Clock::time_point last_{};
    unsigned total_{}, missed_{}, ignored_{};
    bool secured_{};
    std::string notice_, error_;

    const Packet& at(unsigned i) const {
        return ring_[(cpu_.next + Profiler::window - cpu_.count + i) % Profiler::window];
    }
    void append(const Packet& packet) {
        if (cpu_.count && std::string_view(at(cpu_.count - 1).scene) != packet.scene) cpu_ = {};
        ring_[cpu_.next] = packet;
        cpu_.push(packet.ms);
        ++total_;
        last_ = Clock::now();
    }
    Alpha::Engine::Status start(bool remote) {
        using namespace Alpha::Engine;
        Net::SceneCredentials key;
        if (remote) {
            const auto* secret = std::getenv("ALPHA_PROFILER_KEY");
            if (!secret) return fail("Set ALPHA_PROFILER_KEY to enable LAN profiling");
            if (auto s = key.setHex(1, secret); !s) return s;
        }
        if (auto s = receiver_.listen(RemoteProfiler::port, remote ? &key : nullptr); !s) return s;
        secured_ = remote;
        total_ = missed_ = ignored_ = 0;
        cpu_ = {};
        notice_.clear();
        error_.clear();
        return {};
    }
    Alpha::Engine::Result<std::string> save(const std::filesystem::path& build) const {
        using namespace Alpha::Engine;
        using Alpha::Json::Object;
        using Alpha::Json::Array;
        using Schema = Alpha::Engine::detail::FrameProfileData<false>;
        Array frames, gpu, rss, graphics;
        for (unsigned i = 0; i < cpu_.count; ++i) {
            const auto& item = at(i);
            Array zones;
            for (unsigned j = 0; j < item.count; ++j) {
                const auto& zone = item.zones[j];
                zones.emplace_back(Object{{"phase",Schema::label(zone.phase)},{"name",Schema::label(zone.name)},
                                          {"selfMs",zone.ms}});
            }
            frames.emplace_back(Object{{"frame",item.sequence},{"ms",item.ms},{"zones",std::move(zones)},
                {"omitted",item.omitted},{"jobs",Object{{"workers",item.workers},{"participants",item.participants}}}});
            if (item.gpu) gpu.emplace_back(item.gpuMs);
            if (item.rssMiB) rss.emplace_back(item.rssMiB);
            if (item.graphics) graphics.emplace_back(item.graphicsMiB);
        }
        Object doc{{"schema",1},{"scope","live"},{"scene",Schema::label(at(0).scene)},
            {"frames",std::move(frames)},{"gpu",Object{{"ms",std::move(gpu)}}},
            {"memory",Object{{"processRssMiB",std::move(rss)},{"graphicsMiB",std::move(graphics)}}},
            {"transport",Object{{"missed",missed_},{"ignored",ignored_}}}};
        auto bytes = Alpha::Json::Codec{}.serialize(std::move(doc));
        if (!bytes) return fail(bytes.error());
        auto profile = ProfileImport::inspect(std::move(*bytes),false);
        if (!profile) return fail(profile.error());
        return profile->save(build);
    }
public:
    void poll() {
        if (!receiver_.listening()) return;
        auto n = receiver_.poll([this](const Packet& frame) { append(frame); });
        if (!n) error_ = n.error();
        else if (*n) error_.clear();
        missed_ = receiver_.missed();
        ignored_ = receiver_.ignored();
    }
    void draw(Surface& ui, Box box, const std::filesystem::path& build) {
        if (box.h < 22 || box.w < 210) return;
        int x = box.x, y = box.y;
        auto button = [&](int width, const char* text, bool enabled = true) {
            if (x + width > box.x + box.w) { x = box.x; y += 23; }
            const Box area{x, y, width-2, 21};
            x += width;
            return y + 21 <= box.y + box.h && ui.button(area,text,false,enabled);
        };
        if (receiver_.listening()) {
            if (button(68,"Stop")) { receiver_.close(); error_.clear(); }
        } else {
            for (bool remote : {false,true}) {
                if (!button(94,remote ? "Secure LAN" : "Loopback")) continue;
                if (auto s = start(remote); !s) error_ = s.error();
                break;
            }
        }
        if (button(78,"Save JSON",cpu_.count > 0)) {
            auto file = save(build);
            if (!file) error_ = file.error();
            else { error_.clear(); notice_ = "Saved profiles/" + *file; }
        }
        y += 24;
        auto line = [&](std::string_view text, unsigned tone = Palette::text) {
            if (y + 19 <= box.y + box.h) ui.text({box.x,y,box.w,19},text,tone);
            y += 20;
        };
        if (!error_.empty()) line(error_,Palette::warning);
        else if (!notice_.empty()) line(notice_,Palette::success);
        if (!receiver_.listening() && !cpu_.count) {
            line("Receive frame timings on UDP 41736",Palette::heading);
            line("Loopback accepts local applications only.",Palette::muted);
            line("Secure LAN requires a separate profiling key.",Palette::muted);
            return;
        }
        char text[190];
        std::snprintf(text,sizeof(text),"%s    %u frames    %u missed    %u ignored",
            !receiver_.listening() ? "Stopped" : secured_ ? "LAN 41736" : "Local 41736",total_,missed_,ignored_);
        line(text,missed_ || ignored_ ? Palette::warning : Palette::secondary);
        if (!cpu_.count) { line("Waiting for frames",Palette::muted); return; }
        if (receiver_.listening() && Clock::now() - last_ > std::chrono::seconds(2))
            line("No recent frames. Stop and reconnect after a restart.",Palette::warning);
        const auto& item = at(cpu_.count - 1);
        std::snprintf(text,sizeof(text),"%s   #%u    CPU %.3f ms    p95 %.3f ms",
            item.scene,item.sequence,item.ms,cpu_.p95());
        line(text,Palette::heading);
        std::snprintf(text,sizeof(text),"GPU %s    RSS %.1f MiB    Jobs %u/%u",
            item.gpu ? (std::to_string(item.gpuMs) + " ms").c_str() : "n/a",
            item.rssMiB,item.participants,item.workers);
        line(text);
        if (item.omitted) line("Slowest zones only. Full export available on device.",Palette::warning);
        for (unsigned i = 0; i < item.count; ++i) {
            const auto& zone = item.zones[i];
            std::snprintf(text,sizeof(text),"%.3f ms    %s    %s",zone.ms,zone.phase,zone.name);
            line(text,i == 0 ? Palette::heading : Palette::secondary);
        }
    }
};
}
