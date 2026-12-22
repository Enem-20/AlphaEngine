#pragma once

#include <Alpha/Engine/Script.hpp>

struct Pilot {
    static constexpr auto type = "Glider.Pilot.v2";
    static constexpr bool saveState = true;
    unsigned state{};
    float response = 12.f;

    void Awake(Alpha::Engine::ScriptContext& self) {
        if (self.argument() == "smooth") response = 8.f;
    }

    void Update(Alpha::Engine::ScriptContext& self, float) {
        using Alpha::Engine::GameButton;
        const auto keys = self.input();
        if (keys.down(GameButton::Cross)) state = 12;
        auto& t = self.transform();
        const int dx = int(keys.held(GameButton::Right)) - int(keys.held(GameButton::Left));
        const int dy = int(keys.held(GameButton::Down)) - int(keys.held(GameButton::Up));
        auto clamp = [](int value, int max) { return value < 0 ? 0 : value > max ? max : value; };
        t.position.x = clamp(int(t.position.x) + 2 * dx + (state ? 3 : 0), int(self.host().width) - 32);
        t.position.y = clamp(int(t.position.y) + 2 * dy, int(self.host().height) - 32);
        if (state) --state;
        t.rotation.z = dy * 13.f;
    }
};
