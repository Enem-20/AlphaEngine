#include <Alpha/Engine/Engine.hpp>
#include "Sky.hpp"
#include "Panel.hpp"
using namespace Alpha::Engine;
using namespace Alpha::Engine::MegaDrive;

namespace {
constexpr auto emptyCell = TileMaterial::fromIndex(0, 0);
constexpr auto scoreCell = TileMaterial::fromIndex(2, 0);
constexpr auto shipSkin = TileMaterial::fromIndex(8, 0);
constexpr auto gemSkin = TileMaterial::fromIndex(12, 0);
constexpr Tile stars[] = {
    {{0,0,0x2000,0,0,0,0,0}},
    {{0,0x4000,0x42400,0x4000,0,0,0,0}},
    {{0x44444444,0,0,0,0,0,0,0}},
    {{0x50000005,0x55000055,0x45500554,0x44555544,0x44455444,0x44444444,0x44444444,0x44444444}},
    {{0x44444444,0x44444444,0x44444444,0x44444444,0x44444444,0x44444444,0x44444444,0x44444444}}
};
// Patterns for 16x16 hardware sprites are stored by column.
constexpr Tile ship[] = {
    {{0,0x1000,0x1100,0x5111,0x5511,0x35551111,0x03351111,0x33351111}},
    {{0x33351111,0x03351111,0x35551111,0x5511,0x5111,0x1100,0x1000,0}},
    {{0,0,0,0x10000000,0x11000000,0x11110000,0x22211100,0x22221111}},
    {{0x22221111,0x22211100,0x11110000,0x11000000,0x10000000,0,0,0}}
};
constexpr Tile gem[] = {
    {{0x3,0x32,0x322,0x3222,0x3223,0x32233,0x322333,0x3223333}},
    {{0x3223333,0x323333,0x32333,0x3333,0x3333,0x333,0x33,0x3}},
    {{0x30000000,0x23000000,0x22300000,0x22230000,0x32230000,0x33223000,0x33322300,0x33332230}},
    {{0x33332230,0x33332300,0x33323000,0x33330000,0x33330000,0x33300000,0x33000000,0x30000000}}
};

void backdrop() {
    color(0,0x200); color(1,0xee6); color(2,0xeee); color(3,0x28e); color(4,0x222); color(5,0x644);
    for (unsigned n = 0; n < 5; ++n) tile(n + 1, stars[n]);
    for (unsigned n = 0; n < 4; ++n) {
        tile(n + 8, ship[n]);
        tile(n + 12, gem[n]);
    }
    Orbit::drawSky();
    for (unsigned x = 0; x < columns; ++x) {
        cell(x, 2, 3);
        cell(x, 25, 4);
        cell(x, 26, 5);
        cell(x, 27, 5);
    }
}
struct Pilot {
    void Update(FixedScriptContext& context, float) {
        auto& body = *context.getComponent<Body2D>();
        const auto pad = context.input();
        const bool boost = pad.held(GameButton::Square) || pad.held(GameButton::Cross) || pad.held(GameButton::Circle);
        const int speed = boost ? 2 : 1;
        body.velocity[0] = Fixed(speed * (pad.held(GameButton::Right) - pad.held(GameButton::Left)));
        body.velocity[1] = Fixed(speed * (pad.held(GameButton::Down) - pad.held(GameButton::Up)));
    }
};

using Host = CartridgeRuntime<2, Sprite, Body2D, Pilot>;
struct Round {
    ScenePhysics<2, 2> physics;
    AudioVoice engine;
    unsigned score{};
    unsigned player{}, pickup{};

    Status spawn(Host& game, const char* name, unsigned& id, bool sensor) {
        auto result = game.createObject(name);
        if (!result) return fail(result.error());
        auto* object = *result;
        id = object->id();
        auto* body = object->addComponent<Body2D>();
        auto* visual = object->addComponent<Sprite>();
        if (!body || !visual) return fail("Missing Orbit components");
        visual->attributes = (sensor ? gemSkin : shipSkin).attributes();
        body->user = id;
        body->half[0] = body->half[1] = Fixed(7);
        body->sensor = sensor;
        if (sensor) body->inverseMass = Fixed{};
        else if (!object->addComponent<Pilot>()) return fail("Cannot add pilot");
        return {};
    }
    void reset(Host& game) {
        game.audio().stopAll();
        while (score) game.ui().cell(score--, 1, emptyCell);
        auto* shipBody = game.findObject(player)->getComponent<Body2D>();
        auto* gemBody = game.findObject(pickup)->getComponent<Body2D>();
        shipBody->position[0] = Fixed(64);
        gemBody->position[0] = Fixed(232);
        shipBody->position[1] = gemBody->position[1] = Fixed(104);
    }
    Status start(Host& game) {
        backdrop();
        Orbit::panelLayout();
        physics.solver.iterations = 1;
        if (auto s = spawn(game, "Ship", player, false); !s) return s;
        if (auto s = spawn(game, "Gem", pickup, true); !s) return s;
        reset(game);
        return {};
    }
    Status update(Host& game) {
        auto& audio = game.audio();
        const auto pad = game.input();
        auto* body = game.findObject(player)->getComponent<Body2D>();
        const auto fast = [](Fixed speed) { return speed == Fixed(2) || speed == Fixed(-2); };
        if (fast(body->velocity[0]) || fast(body->velocity[1])) {
            if (!audio.owns(engine)) engine = audio.start(Sound::noise(Noise::WhiteMedium, 0), 5);
        } else audio.stop(engine);

        bool collected = false;
        auto s = physics.step(game, Fixed(1), [&](const Body2D&, const Body2D&, const Contact2D& hit) {
            collected = hit.depth > Fixed{};
        });
        if (!s) return s;
        constrain(*body, 0, 304, 24, 184);
        if (collected) {
            game.ui().cell(++score, 1, scoreCell);
            auto& target = *game.findObject(pickup)->getComponent<Body2D>();
            target.position[0] = Fixed(24 + int((score * 103) & 255));
            target.position[1] = Fixed(32 + int((score * 67) & 127));
            audio.play(Sound::tone(700, 1550, 12), 10);
            audio.play(Sound::fm(520, 7), 8);
        }
        if (pad.down(GameButton::Start) || score == 38) reset(game);
        return {};
    }
    Status frame(Host& game, float dt) {
        const auto pad = game.input();
        const bool save = pad.down(GameButton::Start) && pad.held(GameButton::Square);
        const bool load = pad.down(GameButton::Start) && pad.held(GameButton::Cross);
        if (save) {
            if (game.saveGame("ORBIT", score)) game.audio().play(Sound::tone(400, 720, 8), 9);
        } else if (load) {
            const auto old = score;
            if (game.loadGame("ORBIT", score)) {
                auto valid = [&](unsigned id) {
                    auto* object = game.findObject(id);
                    return object && object->getComponent<Body2D>() && object->getComponent<Sprite>();
                };
                if (score >= 38 || !valid(player) || !valid(pickup) || !game.findObject(player)->getComponent<Pilot>())
                    return fail("Invalid Orbit save");
                game.audio().stopAll();
                for (unsigned i = 1; i <= old || i <= score; ++i)
                    game.ui().cell(i, 1, i <= score ? scoreCell.attributes() : emptyCell.attributes());
                game.audio().play(Sound::tone(720, 400, 8), 9);
            }
        }
        return game.tick(dt, !save && !load, [&]() -> Status {
            if (!save && !load) {
                if (auto s = update(game); !s) return s;
            }
            game.each<Body2D, Sprite>([](const Body2D& body, Sprite& view) {
                view.x = short(body.position[0].integer());
                view.y = short(body.position[1].integer());
            });
            return {};
        });
    }
};
}

extern "C" void alphaMain() {
    if (!Game::launch<Round, Host>()) {
        color(0, 0x00e);
        display(true);
    }
}
