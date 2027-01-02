#pragma once

namespace Alpha::Engine {
// Packed keyframes are sorted by track and tick. The caller binds each
// numeric track to a camera, animation, audio bus or game-specific signal.
struct SequenceKey {
    unsigned short track{}, tick{};
    short value{};
    unsigned short mode{}; // 0 hold, 1 linear to next, 2 event
};

class Sequence {
    const SequenceKey* keys_{};
    unsigned size_{};

    constexpr unsigned lower(unsigned track, unsigned tick) const {
        unsigned lo = 0, hi = size_;
        while (lo < hi) {
            const unsigned mid = lo + (hi - lo) / 2;
            const auto& k = keys_[mid];
            if (k.track < track || (k.track == track && k.tick < tick)) lo = mid + 1;
            else hi = mid;
        }
        return lo;
    }
public:
    constexpr Sequence(const SequenceKey* keys, unsigned size) : keys_(keys), size_(size) {}
    template<unsigned N>
    constexpr explicit Sequence(const SequenceKey (&keys)[N]) : Sequence(keys, N) {}
    constexpr const SequenceKey* nextKey(unsigned track, unsigned tick) const {
        const unsigned index=lower(track,tick);
        return index<size_ && keys_[index].track==track ? keys_+index : nullptr;
    }
    constexpr bool valid() const {
        if (!keys_ || !size_) return false;
        for (unsigned i = 0; i < size_; ++i) {
            const auto k = keys_[i];
            if (k.mode > 2) return false;
            if (!i) continue;
            const auto p = keys_[i-1];
            if (k.track < p.track || (k.track == p.track &&
                (k.tick <= p.tick || (k.mode == 2) != (p.mode == 2)))) return false;
        }
        return true;
    }
    // Requires valid(). Integer math also works on 68000 without an FPU.
    constexpr int sample(unsigned track, unsigned tick, int fallback = 0) const {
        if (tick > 65535) tick = 65535;
        unsigned next = lower(track, tick + 1);
        if (!next) return fallback;
        auto k = keys_[next-1];
        if (k.track != track || k.mode == 2) return fallback;
        if (!k.mode || next == size_ || keys_[next].track != track) return k.value;
        const auto& to = keys_[next];
        int change = int(to.value) - k.value;
        const auto step = unsigned(change < 0 ? -change : change) * (tick-k.tick) / unsigned(to.tick-k.tick);
        return k.value + (change < 0 ? -int(step) : int(step));
    }
    template<class Fire> requires requires(Fire& f, const SequenceKey& k) { f(k); }
    constexpr void events(unsigned track, unsigned first, unsigned end, Fire&& fire) const {
        for (unsigned i = lower(track, first); i < size_; ++i) {
            const auto& k = keys_[i];
            if (k.track != track || k.tick >= end || k.mode != 2) return;
            fire(k);
        }
    }
};
}
