#pragma once

namespace Alpha::Engine {
// Optional, owned by the caller. Store only the buses, never voices or device state.
template<class Mixer>
requires requires(Mixer& m) { m.master.valid(); m.buses[0].gain; Mixer::groups; }
class AudioTransition {
    using Bus = decltype(Mixer::master);
    struct Snapshot {
        Bus master, buses[Mixer::groups];
        constexpr void capture(const Mixer& mixer) {
            master = mixer.master;
            bool solo{};
            for (const auto& bus : mixer.buses) solo |= bus.solo;
            for (unsigned i = 0; i < Mixer::groups; ++i) {
                buses[i] = mixer.buses[i];
                if (solo && !buses[i].solo) buses[i].mute = true;
            }
        }
    } from_;
    Bus target_[Mixer::groups + 1];
    unsigned short elapsed_{}, duration_{};

    static constexpr bool valid(const Mixer& m) {
        if (m.master.solo || !m.master.valid()) return false;
        for (const auto& bus : m.buses) if (!bus.valid()) return false;
        return true;
    }
    static constexpr Bus blend(const Bus& a, const Bus& b, bool muted, unsigned phase) {
        Bus out{};
        // Mute and solo are converted to effective gain until the last tick.
        auto low = a.mute ? 0 : a.gain;
        auto high = muted ? 0 : b.gain;
        if constexpr (requires { a.pitch; a.echo; a.delay; }) {
            const auto t = float(phase) / 32768.f;
            auto lerp = [t](float x, float y) { return x + (y - x) * t; };
            out.gain = lerp(low, high);
            out.pitch = lerp(a.pitch, b.pitch);
            out.pan = lerp(a.pan, b.pan);
            out.echo = lerp(a.echo, b.echo);
            out.delay = lerp(a.delay, b.delay);
        } else {
            // Q8 gain and three hardware pan positions on the Mega Drive.
            out.gain = (unsigned(low) * (32768 - phase) + unsigned(high) * phase + 16384) >> 15;
            const int pan = int(a.pan) * int(32768 - phase) + int(b.pan) * int(phase);
            out.pan = (pan > 16384) - (pan < -16384);
        }
        return out;
    }
    constexpr void finish(Mixer& mixer) const {
        mixer.master = target_[0];
        for (unsigned i = 0; i < Mixer::groups; ++i) mixer.buses[i] = target_[i + 1];
    }
public:
    // Both arguments may alias. A new transition begins at the current audible mix.
    [[nodiscard]] constexpr bool start(Mixer& mixer, const Mixer& target, unsigned ticks) {
        if (ticks > 65535 || !valid(mixer) || !valid(target)) return false;
        from_.capture(mixer);
        target_[0] = target.master;
        for (unsigned i = 0; i < Mixer::groups; ++i) target_[i + 1] = target.buses[i];
        duration_ = static_cast<unsigned short>(ticks);
        elapsed_ = 0;
        if (!ticks) finish(mixer);
        return true;
    }
    constexpr bool active() const { return elapsed_ != duration_; }
    constexpr void advance(Mixer& mixer, unsigned ticks = 1) {
        if (!active() || !ticks) return;
        const auto left = unsigned(duration_ - elapsed_);
        if (ticks >= left) {
            elapsed_ = duration_;
            finish(mixer);
            return;
        }
        elapsed_ += ticks;
        const unsigned phase = (unsigned(elapsed_) << 15) / duration_;
        mixer.master = blend(from_.master, target_[0], target_[0].mute, phase);
        bool solo{};
        for (unsigned i = 0; i < Mixer::groups; ++i) solo |= target_[i + 1].solo;
        for (unsigned i = 0; i < Mixer::groups; ++i) {
            const auto& b = target_[i + 1];
            mixer.buses[i] = blend(from_.buses[i], b, b.mute || (solo && !b.solo), phase);
        }
    }
};
}
