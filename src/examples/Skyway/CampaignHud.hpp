#pragma once

#include "Campaign.hpp"
#include "DispatchHud.hpp"

namespace Skyway {
class CampaignHud {
    using Kind = Manifest::Kind;
    using State = Campaign::State;
    using Frame = Alpha::Engine::FrameEncoder;
    Frame& frame;
    DispatchHud label;
    static constexpr auto ink = DispatchHud::ink, paper = DispatchHud::paper;
    static constexpr auto gold = DispatchHud::gold, mint = DispatchHud::mint;

    bool guide(const Course& game, const Campaign& order) {
        const auto i = order.next(game);
        const auto& route = order.route;
        if (i == route.length) return label.centered(212, "CHECKPOINT", 2, mint);
        const auto mark = route.marks[i];
        const auto kind = mark.kind;
        const char* cue = kind == Kind::Gate ? "GATE" : kind == Kind::Gap ? "JUMP GAP" :
                          kind == Kind::Block ? "JUMP BOX" : kind == Kind::Tower ? "AVOID" :
                          kind == Kind::Beacon ? "JUMP TO" : "PICK UP";
        const auto distance = int(i - game.segment) * Course::length + mark.at() - game.progress;
        const bool jump = kind == Kind::Gap || kind == Kind::Beacon || kind == Kind::Block;
        const auto color = jump && distance >= 48 && distance <= 144 ? gold : paper;
        if (!label.text(16, 211, cue, 2, color)) return false;
        if (kind != Kind::Block && kind != Kind::Gap) {
            const auto offset = std::abs(mark.x - game.x);
            const bool safe = kind == Kind::Tower ? offset >= 55 : offset <= route.radius();
            const char* lane = mark.x < 0 ? "LEFT" : mark.x > 0 ? "RIGHT" : "CENTER";
            if (!label.text(122, 211, lane, 2, safe ? mint : gold)) return false;
        }
        if (!frame.fill(210, 220, 90, 4, 0x37506a) ||
            !frame.fill(210, 220, 1 + 89 * (576 - distance) / 576, 4, color)) return false;
        if (jump && color == gold) return label.text(230, 209, "JUMP NOW", 1, gold);
        if (order.feedback)
            return label.text(230, 209, order.picked ? "GOT BAG" : "MISSED", 1, order.picked ? mint : gold);
        return !route.wind() || label.text(222, 209, route.wind() < 0 ? "WIND LEFT" : "WIND RIGHT", 1, paper);
    }

public:
    explicit CampaignHud(Frame& output) : frame(output), label(output) {}

    bool draw(const Course& game, const Campaign& order) {
        const auto& route = order.route;
        constexpr const char* names[]{"SUN QUAY", "IRON ROW", "KITE HILL", "NEON PARK", "FROST BAY", "THE CROWN"};
        const char zone[]{char('1' + route.district()), '/', '6', 0};
        const char job[]{'J','O','B',' ',char('1' + route.job()), '/', '4', 0};
        const char leg[]{'L','E','G',' ',char('1' + route.stage()), '/', '3', 0};
        const char bags[]{'B','A','G','S',' ',char('0' + order.collected), '/', char('0' + route.required), 0};
        const char lives[]{'H','P',' ',char('0' + order.tries), 0};
        if (!frame.fill(8, 8, 304, 22, ink) ||
            !label.text(15, 14, zone, 1, mint) || !label.text(40, 14, names[route.district()], 1, paper) ||
            !label.text(103, 14, job, 1, paper) || !label.text(153, 14, leg, 1, paper) ||
            !label.text(201, 14, bags, 1, order.collected >= route.required ? mint : gold) ||
            !label.text(268, 14, lives, 1, gold) ||
            !frame.fill(8, 27, 1 + 303 * game.tick / (route.length * 64), 3, mint) ||
            !frame.fill(8, 204, 304, 26, ink) || !guide(game, order)) return false;

        switch (order.state) {
        case State::Briefing: {
            constexpr const char* titles[]{"PARCEL POST", "GLASS EXPRESS", "AIR MAIL", "NIGHT RELAY"};
            constexpr const char* notes[]{"RUN INTO GOLD BAGS / JUMP GAPS", "STEER AROUND THE TALL TOWERS",
                                          "JUMP FOR THE BLUE BAGS", "AIM FOR GATES / GET BOTH BAG TYPES"};
            return label.card(titles[route.job()], notes[route.job()], mint);
        }
        case State::Retry: {
            constexpr const char* reason[]{"", "BLOCK HIT", "MISSED JUMP", "TOWER HIT", "MISSED GATE", "NEED MORE BAGS"};
            return label.card(reason[unsigned(order.miss)], "RETRY FROM THIS CHECKPOINT", gold);
        }
        case State::Restart: return label.card("OUT OF TRIES", "RESTART THIS JOB", gold);
        case State::Won: return label.card("CITY COMPLETE", "ALL 24 JOBS DELIVERED / PLAY AGAIN", mint);
        case State::Running: return !game.paused || label.card("PAUSED", "TAB / SELECT TO RETRY THIS LEG", gold);
        }
        return false;
    }
};
} // namespace Skyway
