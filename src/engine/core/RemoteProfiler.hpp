#pragma once
#if !ALPHA_PS1 && !ALPHA_MEGADRIVE
#include <Alpha/Engine/FrameRecorder.hpp>
#include <Alpha/Engine/SecureDatagram.hpp>
#include <Alpha/Engine/FixedArchive.hpp>
#include <cmath>

namespace Alpha::Engine {
// One frame per datagram. A slow or detached viewer cannot exert backpressure
// on the application. Neither the transport nor the recorder handles commands.
struct RemoteFrame {
    static constexpr auto type = "Alpha.RemoteFrame.v1";
    static constexpr unsigned capacity = 12;
    struct Zone { char phase[16], name[56]; float ms; };
    unsigned sequence{}, omitted{}, count{}, workers{}, participants{};
    float ms{}, gpuMs{}, rssMiB{}, graphicsMiB{};
    bool gpu{}, graphics{};
    char scene[64]{};
    Zone zones[capacity]{};

    bool valid() const {
        auto sane = [](float n) { return n >= 0 && n < 1.e10f; };
        auto label = [](const auto& data) {
            if (data[std::size(data)-1]) return false;
            for (unsigned char c : data) if (c && c < 32) return false;
            return true;
        };
        if (!sequence || count > capacity || !sane(ms) || !sane(gpuMs) ||
            !sane(rssMiB) || !sane(graphicsMiB) || !label(scene)) return false;
        for (unsigned i = 0; i < count; ++i)
            if (!sane(zones[i].ms) || !label(zones[i].phase) || !label(zones[i].name)) return false;
        return true;
    }
};

class RemoteProfiler {
    Net::SecureDatagram sealed_;
    Net::Datagram local_;
    Net::Endpoint endpoint_{};
    unsigned sequence_{};
    bool secured_{}, ready_{};
public:
    static constexpr unsigned short port = 41736;
    [[nodiscard]] Status connect(Net::Endpoint editor = Net::Endpoint::loopback(port),
                                 const Net::SceneCredentials* credentials = nullptr) {
        if (ready_) return fail("Profiler is already connected");
        if (!editor.port || !editor.address) return fail("Expected a profiler endpoint");
        if (credentials) {
            if (auto s = sealed_.openClient(editor, 1, credentials); !s) return s;
            if (auto s = sealed_.begin(editor, 1); !s) return s;
        } else {
            if (editor.address != Net::Endpoint::loopback(0).address)
                return fail("Remote profiling requires a dedicated profiling key");
            if (auto s = local_.open(Net::Endpoint::loopback(0)); !s) return s;
        }
        secured_ = credentials != nullptr;
        endpoint_ = editor;
        ready_ = true;
        return {};
    }
    void close() {
        ready_ = false;
        sealed_.close();
        local_.close();
        sequence_ = 0;
    }
    // Call once after the frame scope, on the simulation thread.
    [[nodiscard]] Status publish(const FrameProfiler& profiler, std::string_view scene = {},
                                 unsigned workers = 0, unsigned participants = 0) {
        if (!ready_ || !profiler.history().count) return fail("No connection or completed frame");
        if (scene.size() >= sizeof(RemoteFrame::scene)) return fail("Scene label exceeds 63 bytes");
        RemoteFrame packet;
        packet.sequence = ++sequence_;
        packet.workers = workers;
        packet.participants = participants;
        scene.copy(packet.scene, scene.size());
        const auto& frame = profiler.latest();
        packet.ms = frame.ms;
        packet.omitted = frame.dropped + frame.count - std::min(frame.count, packet.capacity);
        // Stable ordering by self time without allocating during a frame.
        const FrameProfiler::Sample* top[RemoteFrame::capacity]{};
        for (const auto& sample : frame.samples()) {
            unsigned pos = packet.count;
            while (pos && sample.ms > top[pos-1]->ms) {
                if (pos < packet.capacity) top[pos] = top[pos-1];
                --pos;
            }
            if (pos < packet.capacity) top[pos] = &sample;
            if (packet.count < packet.capacity) ++packet.count;
        }
        for (unsigned i = 0; i < packet.count; ++i) {
            auto& zone = packet.zones[i];
            const auto& entry = *top[i];
            std::string_view(entry.phase).copy(zone.phase, sizeof(zone.phase)-1);
            std::string_view(entry.name).copy(zone.name, sizeof(zone.name)-1);
            zone.ms = entry.ms;
        }
        const auto& gpu = profiler.gpuHistory();
        const auto& memory = profiler.memory();
        packet.gpu = gpu.count && !profiler.gpuUnavailable();
        if (packet.gpu) packet.gpuMs = gpu[gpu.count - 1];
        packet.rssMiB = float(memory.process.resident / 1048576.);
        packet.graphics = memory.hasGraphics && memory.graphicsMiB.count;
        if (packet.graphics) packet.graphicsMiB = memory.graphicsMiB[memory.graphicsMiB.count - 1];
        unsigned char bytes[Net::SecureDatagram::mtu];
        FixedWriter out(bytes, sizeof(bytes), fixedSchema<RemoteFrame>());
        if (!out.tryWrite(packet)) return fail("Remote frame exceeds the transport budget");
        auto size = out.finish();
        if (!size) return fail(size.error());
        const std::span<const unsigned char> plain(bytes, *size);
        if (!secured_) return local_.send(endpoint_, plain);
        auto sealed = sealed_.protect(endpoint_, plain);
        if (!sealed) return fail(sealed.error());
        return sealed_.datagrams().send(endpoint_, *sealed);
    }
};

class ProfileReceiver {
    Net::SecureDatagram sealed_;
    Net::Datagram local_;
    Net::Endpoint peer_{};
    unsigned last_{}, missed_{}, ignored_{};
    bool secured_{}, ready_{};
public:
    [[nodiscard]] Status listen(unsigned short port = RemoteProfiler::port,
                                const Net::SceneCredentials* credentials = nullptr) {
        if (ready_) return fail("Profiler is already listening");
        auto s = credentials ? sealed_.openServer({0, port}, credentials)
                             : local_.open(Net::Endpoint::loopback(port));
        if (!s) return s;
        secured_ = credentials != nullptr;
        ready_ = true;
        return {};
    }
    auto local() const { return secured_ ? sealed_.local() : local_.local(); }
    unsigned missed() const { return missed_; }
    unsigned ignored() const { return ignored_; }
    bool listening() const { return ready_; }
    void close() {
        ready_ = false;
        sealed_.close();
        local_.close();
        peer_ = {};
        last_ = missed_ = ignored_ = 0;
    }
    // Bound work per draw. Ignore duplicate, foreign and malformed packets,
    // retaining the previous frame until a complete newer one is available.
    [[nodiscard]] Result<unsigned> poll(auto&& accept, unsigned limit = 32) {
        if (!ready_) return fail("Profiler is not listening");
        auto& socket = secured_ ? sealed_.datagrams() : local_;
        unsigned frames{};
        for (unsigned i = 0; i < limit; ++i) {
            Net::Endpoint from;
            unsigned char buffer[Net::Datagram::mtu];
            auto n = socket.receive(from, buffer);
            if (!n) { ++ignored_; return fail(n.error()); }
            if (!*n) break;
            std::span<unsigned char> message(buffer, *n);
            if ((last_ && peer_ != from) || (secured_ && !sealed_.unprotect(from, message))) {
                ++ignored_;
                continue;
            }
            FixedReader input(message.data(), unsigned(message.size()), fixedSchema<RemoteFrame>(), 0);
            RemoteFrame packet;
            if (!input.tryRead(packet) || !input.finish() || !packet.valid() || packet.sequence <= last_) {
                ++ignored_;
                continue;
            }
            if (secured_) sealed_.accepted(from, 1);
            if (last_) missed_ += packet.sequence - last_ - 1;
            peer_ = from;
            last_ = packet.sequence;
            accept(std::as_const(packet));
            ++frames;
        }
        return frames;
    }
};
}
#endif
