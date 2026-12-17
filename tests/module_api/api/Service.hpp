#pragma once

#include <Alpha/Engine/Module.hpp>

namespace game {
enum class Mode { Idle, Active = 7 };

#if ALPHA_DOCUMENT_FORMATS
struct ScoreOptions {
    static constexpr auto settingsKey = "scoring";
    struct Rules { int multiplier = 1; } rules;
#if API_VERSION == 2
    bool enabled = true;
#endif

    Alpha::Engine::Status validate() const {
        if (rules.multiplier < 1 || rules.multiplier > 10)
            return Alpha::Engine::fail("Expected a multiplier between 1 and 10");
        return {};
    }
    void onApply(void* state) const noexcept {
        auto& factor = *static_cast<int*>(state);
        factor = API_VERSION * rules.multiplier;
#if API_VERSION == 2
        if (!enabled) factor = 0;
#endif
    }
};
#endif

inline int score(const Alpha::Engine::NativeContext& context, int points) {
    return *static_cast<const int*>(context.state) * points;
}
inline int score(std::string_view text) { return static_cast<int>(text.size()); }

struct ActorStats {
    int points;
    std::string label;
    int doubled() const { return 2 * points; }
};

struct Actor {
    int id;
    explicit Actor(int id) : id(id) {}
    int value() const { return API_VERSION * id; }
    Alpha::Engine::Status setId(int next) {
        if (next <= 0) return Alpha::Engine::fail("Invalid actor ID");
        id = next;
        return {};
    }
    ActorStats stats() const { return {value(), "actor-" + std::to_string(id)}; }
    static bool active(Mode mode) { return mode == Mode::Active; }
};

inline Alpha::Engine::Result<Actor> makeActor(int id) {
    if (id <= 0) return Alpha::Engine::fail("Cannot create actor");
    return Actor{id};
}

#if API_VERSION == 2
inline int bonus() { return 42; }
#endif
}

#if API_VERSION == 3
namespace Log {
inline void info(int) {}
}
#endif
