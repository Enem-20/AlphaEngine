#include "stats/Steps.hpp"
#include <Alpha/Engine/Script.hpp>

namespace game::motion {

using Alpha::Engine::ScriptContext;

void move(ScriptContext& ctx, float speed, float dt) {
    const float distance = speed * dt;
    ctx.transform().position.x += ctx.argument() == "right" ? distance : -distance;
}

struct Mover {
#if ALPHA_HAS_STATIC_REFLECTION
    [[=Alpha::Engine::transient]] void* state{};
#endif
    void Update(ScriptContext& ctx, float dt) { move(ctx, stats::walkingSpeed, dt); }
};

#if GAME_SPEED == 2
struct Sprinter {
    void Update(ScriptContext& ctx, float dt) { move(ctx, 2 * stats::walkingSpeed, dt); }
};
#endif

struct Timer {
    static constexpr bool saveState = true;
#if ALPHA_HAS_STATIC_REFLECTION
private:
    [[=Alpha::Engine::transient]] int sinceReload{};
#endif
    int ticks{};
    void Update(ScriptContext& ctx, float) {
        ctx.transform().position.x = ++ticks;
#if ALPHA_HAS_STATIC_REFLECTION
        ctx.transform().position.y = ++sinceReload;
#endif
    }
};

struct Utility {
    static void Update(float) {}
};

struct IntegerUpdate {
    void Update(int) {}
};

static_assert(Alpha::Engine::Script<Mover>);
static_assert(!Alpha::Engine::Script<IntegerUpdate>);
static_assert(!Alpha::Engine::Script<Utility>);
static_assert(!Alpha::Engine::Script<stats::StepState>);

}

#if ALPHA_DOCUMENT_FORMATS
#include "settings/Options.hpp"

class SettingsProbe {
    void Update(Alpha::Engine::ScriptContext& ctx, float) {
        auto view = ctx.settings().get<game::View>();
        ctx.transform().position = {float(game::Movement::offset), float(game::Movement::notifications),
                                    view ? float(view->zoom) : 0.f};
    }
};
#endif
