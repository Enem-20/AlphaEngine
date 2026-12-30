#pragma once
#if !ALPHA_PS1
#include <Alpha/Engine/NetworkProfile.hpp>
#include <Alpha/Engine/FixedArchive.hpp>
#include <cmath>

namespace Alpha::Engine::Net {

// Line protocol for a local child process. Hex keeps arbitrary UTF-8 names,
// locale and CRLF conversion out of the framing. The archive checks version,
// length and checksum before a partial line can replace the previous sample.
struct Monitor {
    static constexpr std::string_view ready = "ALPHA_READY";
    static constexpr std::string_view prefix = "ALPHA_NET ";
    static constexpr unsigned capacity = 4096;

private:
    struct Header {
        static constexpr auto type = "Alpha.Net.Monitor.v1";
        Metrics metrics;
        Profile::Rate rate;
        unsigned count;
    };
    struct Schema { Header header; ComponentTraffic row; };
    static constexpr unsigned limit = (capacity - prefix.size() - 1) / 2;
    static constexpr unsigned schema = fixedSchema<Schema>();
    static int digit(char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        return -1;
    }

public:
    static std::string_view write(const Profile& profile, std::span<char> buffer) {
        if (!profile.active()) return {};
        const auto entries = profile.traffic.entries();
        unsigned char bytes[limit];
        FixedWriter out(bytes, limit, schema);
        if (!out.tryWrite(Header{profile.latest(), profile.perSecond, unsigned(entries.size())})) return {};
        for (const auto& entry : entries) if (!out.tryWrite(entry)) return {};
        const auto size = out.finish();
        if (!size || buffer.size() <= prefix.size() + 2 * *size) return {};
        auto pos = prefix.copy(buffer.data(), prefix.size());
        constexpr char digits[] = "0123456789abcdef";
        for (unsigned i = 0; i < *size; ++i) {
            buffer[pos++] = digits[bytes[i] >> 4];
            buffer[pos++] = digits[bytes[i] & 15];
        }
        buffer[pos] = 0;
        return {buffer.data(), pos};
    }

    static bool parse(std::string_view line, Profile& destination) {
        if (!line.starts_with(prefix)) return false;
        if (line.ends_with('\n')) line.remove_suffix(1);
        if (line.ends_with('\r')) line.remove_suffix(1);
        line.remove_prefix(prefix.size());
        if (line.size() % 2 || line.size() > limit * 2) return false;
        unsigned char bytes[limit];
        for (unsigned i = 0; i < line.size(); i += 2) {
            const auto high = digit(line[i]), low = digit(line[i + 1]);
            if (high < 0 || low < 0) return false;
            bytes[i / 2] = static_cast<unsigned char>((high << 4) | low);
        }
        FixedReader in(bytes, unsigned(line.size() / 2), schema, 0);
        Header data{};
        auto valid = [](float v) { return v >= 0 && std::isfinite(v); };
        if (!in.tryRead(data) || !valid(data.metrics.rttMs) ||
            !valid(data.rate.sentKiB) || !valid(data.rate.receivedKiB)) return false;
        Profile result;
        result.sample(data.metrics, std::chrono::steady_clock::now());
        result.perSecond = data.rate;
        for (unsigned i = 0; i < data.count; ++i) {
            ComponentTraffic row{};
            if (!in.tryRead(row) || row.name[sizeof(row.name) - 1]) return false;
            result.traffic.add(row.id, row.name, row.sentBytes, row.receivedBytes);
            if (result.traffic.entries().size() != i + 1) return false;
        }
        if (!in.finish()) return false;
        destination = result;
        return true;
    }
};
} // namespace Alpha::Engine::Net
#endif
