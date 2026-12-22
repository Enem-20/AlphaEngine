#pragma once

#include <Alpha/Engine/PlayerInput2D.hpp>
#if !ALPHA_PS1
#include <map>
#endif

namespace Alpha::Engine {
template<class Commands>
class PlayerPorts {
    struct Port {
        PlayerInput2D device;
        Commands commands;
#if !ALPHA_PS1
        bool active{};
#endif
    };
#if ALPHA_PS1
    Port ports_[2]{};
#else
    Port primary_;
    std::map<int, Port> ports_;
#endif

  public:
    const Commands& forPlayer(int player) const {
        static constexpr Commands idle{};
#if ALPHA_PS1
        return unsigned(player) < sizeof(ports_) / sizeof(Port) ? ports_[player].commands : idle;
#else
        if (!player) return primary_.commands;
        auto it = ports_.find(player);
        return it != ports_.end() && it->second.active ? it->second.commands : idle;
#endif
    }
    void sample(auto& runtime, [[maybe_unused]] auto&& enumerate) {
#if ALPHA_PS1
        unsigned port = 0;
        for (auto& slot : ports_)
            slot.commands = slot.device.template read<Commands>(runtime, port++);
#else
        for (auto& [_, slot] : ports_) slot.active = false;
        enumerate([&](int id) {
            if (id > 0) ports_[id].active = true;
        });
        auto second = ports_.find(1);
        const bool split = second != ports_.end() && second->second.active;
        auto window = runtime.windows().main();
        auto poll = [&](Port& slot, unsigned id) {
            Commands input{};
            if constexpr (requires { input.keyboard(*window, id, split); })
                if (id < 2 && window) input.keyboard(*window, id, split);
            slot.commands = slot.device.read(runtime, id, input);
        };
        poll(primary_, 0);
        for (auto it = ports_.begin(); it != ports_.end();) {
            if (!it->second.active) it = ports_.erase(it);
            else {
                poll(it->second, unsigned(it->first));
                ++it;
            }
        }
#endif
    }
};
}
