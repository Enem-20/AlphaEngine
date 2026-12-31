#define SKYWAY_CAMPAIGN 1
#include "Campaign.hpp"
#include <cstdio>
#include <cstdlib>

namespace {
using namespace Skyway;
using State = Campaign::State;
using Miss = Campaign::Miss;
using Kind = Manifest::Kind;
using Button = Course::Button;
using Input = Campaign::Input;
#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "Campaign line %d: %s\n", __LINE__, #expr); std::abort(); } } while (false)
constexpr Input press(Button b) { return {.pressed = static_cast<unsigned short>(b)}; }

struct Player {
    Campaign order;
    Course game;

    void play() { order.step(game, order.replayInput(game)); }
    void start() { order.step(game, press(Button::Start)); }
    void until(unsigned checkpoint) {
        for (unsigned i = 0; i < 90000 && order.route.checkpoint != checkpoint; ++i) {
            play();
            CHECK(order.miss == Miss::None);
        }
        CHECK(order.route.checkpoint == checkpoint);
    }
};

unsigned replay() {
    Player player;
    auto& order = player.order;
    auto& game = player.game;
    unsigned frames = 0, briefings = 0, contacts[6]{}, checksum = 17;
    while (order.state != State::Won) {
        CHECK(frames < 90000 && briefings <= 24);
        if (order.state == State::Briefing) ++briefings;
        else {
            CHECK(order.state == State::Running);
            const auto& mark = order.route.marks[game.segment];
            if (game.progress == mark.at()) ++contacts[unsigned(mark.kind)];
            ++frames;
        }
        auto keys = order.replayInput(game);
        checksum = (checksum ^ keys.buttons ^ (unsigned(keys.pressed) << 16)) * 16777619u;
        order.step(game, keys);
        CHECK(order.tries == 3 && order.miss == Miss::None);
        CHECK(game.segment < order.route.length && order.next(game) <= order.route.length);
        CHECK(order.route.required && order.route.required <= 9);
    }
    CHECK(frames == 87552 && briefings == 24 && order.route.checkpoint + 1 == Manifest::total);
    unsigned count = 0;
    for (auto n : contacts) { CHECK(n); count += n; }
    CHECK(count * Course::length / Course::stride == frames);
    player.start();
    CHECK(order.state == State::Running && !order.route.checkpoint && !game.tick);
    std::printf("districts=6 contracts=%u checkpoints=%u contacts=%u active_ticks=%u checksum=%08x\n",
                briefings, Manifest::total, count, frames, checksum);
    return checksum;
}

void retry() {
    Player player;
    auto& order = player.order;
    auto& game = player.game;
    player.until(4);
    for (unsigned i = 0; i < 10; ++i) player.play();
    player.start();
    const auto tick = game.tick;
    order.step(game, press(Button::Cross));
    CHECK(game.paused && game.tick == tick && !game.y);
    order.step(game, press(Button::Select));
    CHECK(!game.paused && !game.tick && order.route.checkpoint == 4);
    for (unsigned i = 0; i < 3; ++i) {
        for (unsigned t = 0; t < 2000 && order.state == State::Running; ++t) order.step(game, {});
        CHECK(order.state == (i < 2 ? State::Retry : State::Restart));
        CHECK(order.tries == 2 - i);
        player.start();
        CHECK(!game.tick && !game.segment && !game.flash && !order.collected);
        CHECK(order.route.checkpoint == (i < 2 ? 4u : 3u));
    }
    CHECK(order.tries == 3);
}

void contacts() {
    for (auto kind : {Kind::Block, Kind::Gap, Kind::Tower, Kind::Gate}) {
        Player p;
        p.start();
        p.order.route.marks[0] = {kind, kind == Kind::Gate ? 96 : 0};
        for (unsigned i = 0; i < 64; ++i) p.order.step(p.game, {});
        CHECK(p.order.state == State::Retry && p.order.tries == 2);
        CHECK(p.order.miss == (kind == Kind::Gap ? Miss::Gap : kind == Kind::Gate ? Miss::Gate :
                               kind == Kind::Tower ? Miss::Tower : Miss::Block));
    }
    Player p;
    p.start();
    for (unsigned i = 0; i < 1024; ++i) {
        auto keys = p.order.replayInput(p.game);
        auto mark = p.order.route.marks[p.game.segment];
        if (mark.kind == Kind::Parcel && p.game.progress == mark.at() - 96)
            keys.pressed = press(Button::Cross).pressed;
        p.order.step(p.game, keys);
    }
    CHECK(p.order.state == State::Retry && p.order.miss == Miss::Quota && !p.order.collected);
}
}

int main() {
    const auto first = replay();
    CHECK(first == 0xfd720471u && replay() == first);
    retry();
    contacts();
}
