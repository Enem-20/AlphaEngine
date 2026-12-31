#pragma once

#include "Campaign.hpp"

namespace Skyway {
// Keep geometry bounded independently of the number of roofs in a contract.
struct CampaignWorld {
    using Kind = Manifest::Kind;
    struct Palette { unsigned sky, horizon, sun, city, shadow, road, trim; };
    static constexpr Palette colors[]{
        {0x599cbe, 0xfcd69c, 0xffe495, 0x487490, 0x293f58, 0x367479, 0x41878a},
        {0xa56b66, 0xffb368, 0xffdc91, 0x805464, 0x482e46, 0x8b5b59, 0x9e7160},
        {0x327799, 0x8ddcce, 0xf6edcd, 0x36717d, 0x1a3a49, 0x316d62, 0x418477},
        {0x251951, 0xb95899, 0xfeaeaf, 0x543573, 0x221d44, 0x534781, 0x655498},
        {0x436691, 0xc7ebf5, 0xe7fbff, 0x6586a7, 0x384e70, 0x497196, 0x5c89a9},
        {0x231f46, 0xe26b67, 0xffcc75, 0x5d3b5c, 0x271c33, 0x615063, 0x765d6e}
    };

    static bool sky(auto& frame, const Course& game, const Manifest& route) {
        const auto zone = route.district();
        const auto c = colors[zone];
        const int sun = zone % 2 ? 56 : 238;
        if (!frame.fill(0, 0, 320, 240, c.shadow) || !frame.fill(0, 0, 320, 91, c.sky) ||
            !frame.fill(0, 91, 320, 38, c.horizon) || !frame.fill(sun, 44, 30, 40, c.sun) ||
            !frame.fill(sun - 5, 50, 40, 28, c.sun)) return false;
        for (int i = -1; i <= 12; ++i) {
            const int x = 29 * i - game.camera / 9;
            const int top = 59 + int(((i + 1) * 31 + zone * 37) % 57);
            if (!frame.fill(x, top, 27, 138 - top, c.city) ||
                !frame.fill(x + 4, top + 4, 4, 7, c.sun) ||
                !frame.fill(x + 12, top + 4, 4, 7, c.horizon) ||
                !frame.fill(x + 7 - game.camera / 9, top + 24, 20, 120 - top, c.shadow)) return false;
        }
        return true;
    }

    static bool draw(auto& frame, auto& meshes, const Course& game, const Manifest& route, auto box) {
        const auto c = colors[route.district()];
        const auto first = game.segment;
        const bool trailing = first && route.marks[first - 1].kind == Kind::Gap;
        for (unsigned i = 0; i < 5; ++i) {
            const auto j = first + i;
            const int start = game.progress - int(i) * Course::length;
            const bool gap = j < route.length && route.marks[j].kind == Kind::Gap;
            const int end = start - Course::length + (gap ? 96 : 0);
            const int front = i ? start : trailing ? std::min(96, start) : 96;
            if (front > end && !box(0, -20, (front + end) / 2, 340, 40, front - end,
                                    j % 2 ? c.road : c.trim)) return false;
        }
        if (!meshes.submit(frame)) return false;
        if ((route.marks[first].kind != Kind::Gap || game.progress < 288) &&
            !box(game.x, 0, 0, 52, 2, 30, c.shadow)) return false;
        for (unsigned i = 0; i < 3 && first + i < route.length; ++i) {
            const auto mark = route.marks[first + i];
            const int z = game.progress - int(i) * Course::length - mark.at();
            const int x = mark.x;
            if (z > 8) continue;
            switch (mark.kind) {
            case Kind::Block:
                if (!box(x, 29, z, 58, 58, 58, 0xe37046)) return false;
                break;
            case Kind::Tower:
                if (!box(x, 116, z, 82, 232, 40, 0xbc3557) ||
                    !box(x, 144, z + 22, 80, 18, 4, 0xffecae)) return false;
                break;
            case Kind::Gap:
                if (!box(0, 1, z + 54, 338, 2, 12, 0xff9259)) return false;
                break;
            case Kind::Gate:
                for (int edge : {-1, 1})
                    if (!box(x + edge * (route.radius() + 6), 114, z, 10, 228, 14, 0x70f5db)) return false;
                if (!box(x, 232, z, 2 * route.radius() + 20, 12, 14, 0xffd46e)) return false;
                break;
            case Kind::Beacon:
            case Kind::Parcel: {
                const bool air = mark.kind == Kind::Beacon;
                const int y = air ? 151 : 38;
                if (!box(x, y, z, 50, 50, 38, air ? 0x4cd5ff : 0xffc44f) ||
                    !box(x, y, z + 21, 11, 50, 4, 0xfff5dc)) return false;
                break;
            }
            }
        }
        return true;
    }
};
} // namespace Skyway
