#pragma once

#include <Alpha/Contracts/Rectangle.hpp>
#include <Alpha/Engine/GameLimits.hpp>

namespace Alpha::Engine::detail {
class RectangleCache {
#if ALPHA_PS1
    unsigned revision_{};
    enum class Kind : unsigned char { Unknown, Empty, Plain };
    Kind kinds_[GameLimits::objects]{};
public:
    void sync(unsigned revision) {
        if (revision == revision_) return;
        revision_ = revision;
        for (auto& kind : kinds_) kind = Kind::Unknown;
    }
    void markEmpty(unsigned slot) { kinds_[slot] = Kind::Empty; }
    void markPlain(unsigned slot) { kinds_[slot] = Kind::Plain; }
    bool lookup(const auto& object, const Rectangle*& out) const {
        auto kind = kinds_[object.slot()];
        if (kind == Kind::Unknown) return false;
        out = kind == Kind::Plain ? object.template getComponent<Rectangle>() : nullptr;
        return true;
    }
#endif
};
}
