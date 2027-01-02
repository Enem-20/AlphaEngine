#pragma once

#if !ALPHA_PS1 && !ALPHA_MEGADRIVE
#include <cstdint>
#include <string>
#include <string_view>

namespace Alpha::Engine {

inline constexpr unsigned networkSnapshotBytes = 32768;

// Zero uses the authored scene ID, never an address or a runtime object slot.
struct NetworkIdentity {
    static constexpr auto type = "Alpha.NetworkIdentity.v1";
    unsigned networkId{};
    std::string fields;

    static constexpr void editorFields(auto& value, auto visit) {
        visit("networkId", value.networkId);
        visit("fields", value.fields);
    }

    static constexpr bool identifier(std::string_view name) {
        if (name.empty()) return false;
        for (unsigned i = 0; i < name.size(); ++i) {
            const char c = name[i];
            if (c != '_' && !(c >= 'a' && c <= 'z') && !(c >= 'A' && c <= 'Z') &&
                !(i && c >= '0' && c <= '9')) return false;
        }
        return true;
    }

    constexpr bool valid() const {
        const std::string_view list = fields;
        if (list.empty()) return true;
        if (list.size() > 4096 || list.back() == ',') return false;
        for (std::size_t start = 0; start < list.size();) {
            const auto item = list.substr(start, list.find(',', start) - start);
            if (!item.contains('.')) return false;
            auto path = item;
            while (true) {
                const auto dot = path.find('.');
                if (!identifier(path.substr(0, dot))) return false;
                if (dot == path.npos) break;
                path.remove_prefix(dot + 1);
            }
            for (auto pos = list.find(item); pos < start; pos = list.find(item, pos + 1))
                if ((!pos || list[pos - 1] == ',') && list[pos + item.size()] == ',') return false;
            start += item.size() + 1;
        }
        return true;
    }
};

struct NetworkTransform {
    static constexpr auto type = "Alpha.NetworkTransform.v1";
    bool position{true}, rotation{true}, scale{};

    static constexpr void editorFields(auto& value, auto visit) {
        visit("position", value.position);
        visit("rotation", value.rotation);
        visit("scale", value.scale);
    }
};

struct NetworkAnimator {
    static constexpr auto type = "Alpha.NetworkAnimator.v1";
    bool clip{true}, playing{true}, speed{true}, inputs{true}, tree{true};

    static constexpr void editorFields(auto& value, auto visit) {
        visit("clip", value.clip);
        visit("playing", value.playing);
        visit("speed", value.speed);
        visit("inputs", value.inputs);
        visit("tree", value.tree);
    }
};

struct NetworkPrefab {
    static constexpr auto type = "Alpha.NetworkPrefab.v1";
    static constexpr unsigned maxCapacity = networkSnapshotBytes / 4;
    unsigned capacity{8};
    constexpr bool valid() const { return capacity >= 1 && capacity <= maxCapacity; }
    static constexpr void editorFields(auto& value, auto visit) { visit("capacity", value.capacity); }
};

struct NetworkPrediction {
    static constexpr auto type = "Alpha.NetworkPrediction.v1";
    unsigned player{1};
    float speed{5.f};
    constexpr bool valid() const { return player >= 1 && player <= 8 && speed > 0 && speed <= 100000; }
    static constexpr void editorFields(auto& value, auto visit) {
        visit("player", value.player);
        visit("speed", value.speed);
    }
};

struct NetworkSession {
    static constexpr auto type = "Alpha.NetworkSession.v1";
    static constexpr unsigned maxBytes = networkSnapshotBytes;
    unsigned role{}, port{37550}, tickRate{30};
    char address[16]{"127.0.0.1"};
    bool secure{};
    unsigned player{1};

    static constexpr void editorFields(auto& value, auto visit) {
        visit("role", value.role);
        visit("address", value.address);
        visit("port", value.port);
        visit("tickRate", value.tickRate);
        visit("secure", value.secure);
        visit("player", value.player);
    }
    static constexpr void editorChoices(auto visit) {
        visit("role", 0, "Offline");
        visit("role", 1, "Server");
        visit("role", 2, "Client");
    }

    // Host byte order. All ones is invalid, including the broadcast address.
    constexpr std::uint32_t ipv4() const {
        std::uint32_t result{};
        unsigned length{}, octet{}, parts{};
        for (char c : address) {
            if (c >= '0' && c <= '9') {
                if ((length && !octet) || ++length > 3) return UINT32_MAX;
                octet = 10 * octet + unsigned(c - '0');
                if (octet > 255) return UINT32_MAX;
            } else {
                if (!length || ++parts > 4) return UINT32_MAX;
                result = (result << 8) | octet;
                if (!c) return parts == 4 ? result : UINT32_MAX;
                if (c != '.') return UINT32_MAX;
                length = octet = 0;
            }
        }
        return UINT32_MAX;
    }

    constexpr bool valid() const {
        const auto ip = ipv4();
        return role <= 2 && player >= 1 && player <= 8 && tickRate >= 1 && tickRate <= 120 &&
               port <= 65535 && (port || role == 1) &&
               ((ip >= 0x01000000 && ip < 0xe0000000) || (!ip && role == 1));
    }
};
}
#endif
