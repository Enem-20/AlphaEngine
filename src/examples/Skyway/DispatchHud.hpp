#pragma once

#include "Delivery.hpp"
#include <Alpha/Engine/Frame.hpp>
#include <array>

namespace Skyway {
class DispatchHud {
    friend class CampaignHud;
    using Frame = Alpha::Engine::FrameEncoder;
    using State = Delivery::State;
    Frame& frame;
    static constexpr unsigned ink = 0x152842, paper = 0xfffae9, gold = 0xffcf68, mint = 0x70f5db;
#if SKYWAY_CAMPAIGN
    static constexpr int width = 96, height = 24;
#else
    static constexpr int width = 96, height = 16;
#endif

    // Five by seven, with a blank texel between glyphs. On PS1 only the
    // one-bit mask (192 bytes, or 288 with campaign digits) is kept in system RAM.
    static consteval auto font() {
        constexpr unsigned char rows[][7]{
            {14,17,17,31,17,17,17}, {30,17,17,30,17,17,30}, {15,16,16,16,16,16,15}, // ABC
            {30,17,17,17,17,17,30}, {31,16,16,30,16,16,31}, {31,16,16,30,16,16,16},
            {15,16,16,23,17,17,15}, {17,17,17,31,17,17,17}, {31,4,4,4,4,4,31},
            {7,2,2,2,2,18,12}, {17,18,20,24,20,18,17}, {16,16,16,16,16,16,31},
            {17,27,21,21,17,17,17}, {17,25,25,21,19,19,17}, {14,17,17,17,17,17,14},
            {30,17,17,30,16,16,16}, {14,17,17,17,21,18,13}, {30,17,17,30,20,18,17},
            {15,16,16,14,1,1,30}, {31,4,4,4,4,4,4}, {17,17,17,17,17,17,14},
            {17,17,17,17,17,10,4}, {17,17,17,21,21,21,10}, {17,17,10,4,10,17,17},
            {17,17,10,4,4,4,4}, {31,1,2,4,8,16,31}, // YZ
            {4,12,4,4,4,4,14}, {14,17,1,2,4,8,31}, {30,1,1,14,1,1,30}, {1,1,2,4,8,16,16},
#if SKYWAY_CAMPAIGN
            {2,6,10,18,31,2,2}, {31,16,16,30,1,1,30}, {14,16,16,30,17,17,14}, // 456
            {31,1,2,4,8,8,8}, {14,17,17,14,17,17,14}, {14,17,17,15,1,1,14}, {14,17,19,21,25,17,14}
#endif
        };
#if ALPHA_PS1
        std::array<unsigned char, width * height / 8> result{};
#else
        std::array<std::uint16_t, width * height> result{};
#endif
        for (int i = 0; i < int(std::size(rows)); ++i)
            for (int y = 0; y < 7; ++y)
                for (int x = 0; x < 5; ++x) {
                    if (!(rows[i][y] & (16 >> x))) continue;
                    const int p = (8 * (i / 16) + y) * width + 6 * (i % 16) + x;
#if ALPHA_PS1
                    result[p / 8] |= 1u << (p % 8);
#else
                    result[p] = 0xffff;
#endif
                }
        return result;
    }

    bool text(int x, int y, const char* value, int scale, unsigned color) {
        for (; *value; ++value, x += 6 * scale) {
            if (*value == ' ') continue;
            const int i =
#if SKYWAY_CAMPAIGN
                *value == '0' ? 36 : *value >= '4' && *value <= '9' ? *value - '4' + 30 :
#endif
                *value == '/' ? 29 : *value >= 'A' ? *value - 'A' : *value - '1' + 26;
            const auto u = static_cast<unsigned char>(6 * (i % 16));
            const auto v = static_cast<unsigned char>(8 * (i / 16));
            if (!frame.submitScreenQuad({short(x), short(y)}, {short(x + 5 * scale), short(y + 7 * scale)},
                                        color, {u, v, 5, 7}, {})) return false;
        }
        return true;
    }
    bool centered(int y, const char* value, int scale, unsigned color) {
        int size = 0;
        while (value[size]) ++size;
        return text(160 - (6 * size - 1) * scale / 2, y, value, scale, color);
    }
    bool card(const char* title, const char* note, unsigned color) {
        return frame.fill(50, 61, 224, 82, 0x26334a) && frame.fill(48, 58, 224, 82, ink) &&
               frame.fill(48, 58, 224, 3, color) && centered(71, title, 2, color) &&
               centered(95, note, 1, paper) && frame.fill(108, 112, 104, 18, color) &&
               centered(118, "START / ENTER", 1, ink);
    }

public:
    explicit DispatchHud(Frame& output) : frame(output) {}
    static Alpha::Engine::TexturePage atlas() {
        alignas(4) static constexpr auto data = font();
#if ALPHA_PS1
        return {.width = width, .height = height, .revision = 1, .mask = data.data()};
#else
        return {data.data(), width, height, 1};
#endif
    }
    bool draw(const Course& game, const Delivery& route) {
        if (route.state == State::Endless)
            return frame.fill(86, 213, 148, 17, ink) && centered(218, "TAB / SELECT   DELIVERY", 1, mint);

        const unsigned leg = std::min(route.delivered, Delivery::legs - 1);
        const int target = Delivery::destination(leg);
        const bool aligned = std::abs(game.x - target) <= Delivery::gateRadius;
        const char* lane = target < 0 ? "LEFT" : target > 0 ? "RIGHT" : "CENTER";
        const char count[]{char('1' + leg), '/', '3', 0};
        constexpr int distance = Delivery::sections * Course::length;
        const int progress = route.state == State::Won ? distance : distance - route.remaining(game);
        if (!frame.fill(10, 10, 300, 24, ink) || !text(17, 15, count, 2, paper) ||
            !frame.fill(60, 19, 60, 6, 0x37506a) || !frame.fill(60, 19, 1 + 59 * progress / distance, 6, gold) ||
            !text(131, 19, "GATE", 1, paper) || !text(162, 15, lane, 2, aligned ? mint : gold))
            return false;
        for (unsigned i = 0; i < Delivery::maxTries; ++i) {
            int x = 251 + 18 * i;
            if (!frame.fill(x, 16, 14, 12, i < route.tries ? gold : 0x37506a) ||
                !frame.fill(x + 5, 16, 4, 5, ink)) return false;
        }

        switch (route.state) {
        case State::Ready: return card("ROOFTOP EXPRESS", "JUMP GAPS AND AIM FOR THREE GATES", mint);
        case State::Arrived: return card("PARCEL DELIVERED", "CONTINUE TO THE NEXT GATE", mint);
        case State::Retry:
            return card(route.miss == Delivery::Miss::Block ? "BLOCK HIT" :
                        route.miss == Delivery::Miss::Gap ? "MISSED JUMP" : "MISSED GATE",
                        "RETRY THIS LEG", gold);
        case State::Won: return card("ROUTE COMPLETE", "THREE DELIVERIES / PLAY AGAIN", mint);
        case State::Lost: return card("OUT OF TRIES", "START A NEW ROUTE", 0xff896a);
        default: return !game.paused || card("PAUSED", "RESUME DELIVERY", gold);
        }
    }
};
} // namespace Skyway
