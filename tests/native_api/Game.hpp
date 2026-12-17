#pragma once

#include <Alpha/Contracts/Rectangle.hpp>
#include <Alpha/Engine/Script.hpp>

#include <string>
#include <string_view>

namespace game {

enum class Mode { Idle, Active = 7 };

inline int score(int points) { return API_VERSION * points; }
inline int score(std::string name) { return static_cast<int>(name.size()); }
inline std::string label(std::string_view name) { return "player-" + std::string(name); }

class Actor {
public:
    explicit Actor(int id) : id_(id) {}

    static bool active(Mode mode) { return mode == Mode::Active; }
    int value() const { return API_VERSION * id_; }

private:
    int secret() const { return -id_; }
    int id_;
};

class PlayerController {
    int state{};
    void Update(Alpha::Engine::ScriptContext& ctx, float) { ctx.transform().rotation.z = static_cast<float>(state); }

public:
    int speed = 1;
    Actor actor() const { return Actor(3); }
    int step(Alpha::Engine::ScriptContext& ctx, int distance) {
        if (ctx.argument() != "runner") return -1;
        auto* rect = ctx.gameObject().get<Alpha::Engine::Rectangle>();
        if (!rect) return -1;
        ++rect->width;
        state += distance * API_VERSION * speed;
        ctx.transform().position.x = static_cast<float>(state);
        ctx.transform().position.y += 1;
        return state;
    }
};

}
