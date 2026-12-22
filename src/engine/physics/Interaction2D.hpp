#pragma once

#include <algorithm>
#include <vector>
#include <random>

namespace Alpha::Engine::Physics {
class Interaction2D {
    struct Hit {
        unsigned id;
        float distance;
        bool current;
    };
    std::vector<Hit> hits_;
    std::minstd_rand random_{1};
    int selected_{-1};

  public:
    enum class Mode { Closest, First, Farthest, Random };

    int selected() const { return selected_; }
    void contact(unsigned id, float distance) {
        auto i = std::ranges::find(hits_, id, &Hit::id);
        if (i == hits_.end())
            hits_.push_back({id, distance, true});
        else {
            i->current = true;
            i->distance = distance;
        }
    }
    void resolve(Mode mode, auto&& onChange) {
        std::erase_if(hits_, [](const Hit& h) { return !h.current; });
        int next = -1;
        if (!hits_.empty()) {
            auto best = hits_.begin();
            if (mode == Mode::Closest)
                best = std::ranges::min_element(hits_, {}, &Hit::distance);
            if (mode == Mode::Farthest)
                best = std::ranges::max_element(hits_, {}, &Hit::distance);
            if (mode == Mode::Random) {
                best = std::ranges::find(hits_, unsigned(selected_), &Hit::id);
                if (best == hits_.end())
                    best = hits_.begin() + random_() % hits_.size();
            }
            next = int(best->id);
        }
        for (auto& h : hits_)
            h.current = false;
        if (selected_ != next) {
            int old = selected_;
            selected_ = next;
            onChange(old, next);
        }
    }
};
}
