#include "AudioHardware.hpp"

namespace Alpha::Engine::MegaDrive::audio {
namespace {
template<class T> inline volatile T& port(unsigned address) {
    return *reinterpret_cast<volatile T*>(address);
}
constexpr unsigned psg = 0xc00011, ym = 0xa04000, reset = 0xa11200, bus = 0xa11100, ram = 0xa00000;

// The Z80 uses local RAM only. The 68000 owns request, the Z80 owns complete.
// A request is rechecked after loading the two words, since BUSREQ can split
// a Z80 word read. All mailbox and sample accesses by the 68000 are byte-wide.
constexpr Byte request = 80, complete = 81, address = 82, count = 84, delay = 86;
constexpr Byte low = 0x60, high = 0x70;
constexpr Byte player[] = {
    0xf3,                     // 00         di
    0xd9,                     // 01         exx
    0x26, 0,                  // 02         ld h,0
    0xd9,                     // 04         exx
    0x0e, 0,                  // 05         ld c,0
    0x3a, request, 0,         // 07 wait:   ld a,(request)
    0xb9,                     // 10         cp c
    0x28, 0xfa,               // 11         jr z,wait
    0x4f,                     // 13         ld c,a
    0x2a, address, 0,         // 14         ld hl,(address)
    0xed, 0x5b, count, 0,     // 17         ld de,(count)
    0x3a, request, 0,         // 21 next:   ld a,(request)
    0xb9,                     // 24         cp c
    0x20, 0xec,               // 25         jr nz,wait
    0x7e,                     // 27         ld a,(hl)
    0xd9,                     // 28         exx
    0x47,                     // 29         ld b,a
    0xe6, 15,                 // 30         and 15
    0xf6, low,                // 32         or low
    0x6f,                     // 34         ld l,a
    0x4e,                     // 35         ld c,(hl)
    0x78,                     // 36         ld a,b
    0x0f, 0x0f, 0x0f, 0x0f,   // 37         rrca x 4
    0xe6, 15,                 // 41         and 15
    0xf6, high,               // 43         or high
    0x6f,                     // 45         ld l,a
    0x7e,                     // 46         ld a,(hl)
    0x81,                     // 47         add a,c
    0xd9,                     // 48         exx
    0x32, 0x01, 0x40,         // 49         ld ($4001),a
    0x23,                     // 52         inc hl
    0x3a, delay, 0,           // 53         ld a,(delay)
    0x47,                     // 56         ld b,a
    0x10, 0xfe,               // 57 spin:   djnz spin
    0x1b,                     // 59         dec de
    0x7a,                     // 60         ld a,d
    0xb3,                     // 61         or e
    0x20, 0xd5,               // 62         jr nz,next
    0x3e, 0x80,               // 64         ld a,$80
    0x32, 0x01, 0x40,         // 66         ld ($4001),a
    0x79,                     // 69         ld a,c
    0x32, complete, 0,        // 70         ld (complete),a
    0x18, 0xbc                // 73         jr wait
};
static_assert(sizeof player <= request && delay < low && high + 16 <= 8192 - GameAudio::sampleCapacity);
Byte command, dacVolume;
bool playing;

void pause() {
    port<Word>(bus) = 0x100;
    while (port<Word>(bus) & 0x100) {}
}

void resume() {
    // Preserve the Z80's selected DAC register across all FM operations.
    port<Byte>(ym) = 0x2a;
    port<Word>(bus) = 0;
}

struct Access {
    Access() { if (playing) pause(); }
    ~Access() { if (playing) resume(); }
};

inline void settle(Word countdown) {
    // DBRA counts through zero. Each taken branch costs 10 clocks on a 68000.
    asm volatile("1: dbra %0,1b" : "+d"(countdown) : : "memory");
}

inline void write(unsigned bank, unsigned reg, Byte value) {
    port<Byte>(ym + bank) = Byte(reg);
    port<Byte>(ym + bank + 1) = value;
    // Allow the YM shift register half a sample (72 M68K clocks) before
    // replacing its address latch, independent of the model's busy flag.
    settle(7);
}

struct Fm {
    unsigned bank, index;
    explicit Fm(unsigned slot) : bank(slot < 7 ? 0 : 2), index(slot < 7 ? slot - 4 : slot - 7) {}
    void set(unsigned reg, Byte value) const { write(bank, reg + index, value); }
    void key(Byte operators) const { write(0, 0x28, Byte(operators | index | (bank << 1))); }
    void gain(Byte volume) const { set(0x4c, volume ? Byte((15 - volume) * 3) : 127); }
};
}

bool initialize() noexcept {
    for (unsigned slot = 0; slot < 4; ++slot) gain(slot, 0);
    // Boot.S leaves RESET asserted. Release it with BUSREQ held to access RAM.
    port<Word>(bus) = 0x100;
    port<Word>(reset) = 0x100;
    pause();
    for (unsigned i = 0; i < sizeof player; ++i) port<Byte>(ram + i) = player[i];
    command = 0;
    dacVolume = 16;
    port<Byte>(ram + request) = 0;
    port<Byte>(ram + complete) = 0;
    port<Word>(reset) = 0;
    settle(20); // at least 192 clocks
    port<Word>(reset) = 0x100;
    pause();
    write(0, 0x22, 0);
    write(0, 0x27, 0x30);
    write(0, 0x2b, 0);
    for (unsigned slot = 4; slot < 10; ++slot) {
        const Fm channel(slot);
        channel.key(0);
        channel.set(0xb0, 4); // algorithm 4, use only the S3 -> S4 pair
        channel.set(0xb4, 0);
        for (unsigned op = 0; op < 16; op += 4) {
            channel.set(0x30 + op, 1);     // no detune, ratio 1
            channel.set(0x40 + op, 127);   // mute
            channel.set(0x50 + op, 31);    // fast attack, no key scaling
            channel.set(0x60 + op, 0);
            channel.set(0x70 + op, 0);
            channel.set(0x80 + op, 15);    // full sustain, fast release
            channel.set(0x90 + op, 0);
        }
    }
    return pal();
}

void shutdown() noexcept { port<Word>(reset) = 0; }

void pitch(unsigned slot, Word period) noexcept {
    port<Byte>(psg) = Byte(0x80 | (slot << 5) | (period & 15));
    port<Byte>(psg) = Byte(period >> 4);
}

void noise(Noise frequency) noexcept { port<Byte>(psg) = Byte(0xe0 | Byte(frequency)); }

void gain(unsigned slot, Byte volume) noexcept {
    if (slot < 4) {
        port<Byte>(psg) = Byte(0x90 | (slot << 5) | (15 - volume));
    } else {
        Access access;
        Fm(slot).gain(volume);
    }
}

void pan(unsigned slot, Pan direction) noexcept {
    Access access;
    Fm(slot).set(0xb4, Byte(direction));
}

void keyOn(unsigned slot, Word frequency, Sound sound, Byte volume) noexcept {
    Access access;
    const Fm channel(slot);
    channel.set(0x34, sound.ratio);
    channel.set(0x44, sound.brightness ? Byte(14 + (15 - sound.brightness) * 3) : 127);
    channel.gain(volume);
    channel.set(0xb4, Byte(sound.pan));
    channel.set(0xa4, Byte(frequency >> 8));
    channel.set(0xa0, Byte(frequency));
    channel.key(0xc0);
}

void keyOff(unsigned slot) noexcept {
    Access access;
    const Fm channel(slot);
    channel.key(0);
    channel.set(0xb4, 0);
}

void upload(Word offset, const Byte* pcm, Word bytes, Byte volume) noexcept {
    // Pre-scale once, outside the playback loop. Full-scale samples copy verbatim.
    if (volume == 15) {
        for (unsigned i = 0; i < bytes; ++i) port<Byte>(ram + offset + i) = pcm[i];
        return;
    }
    const short scale = short((volume * 256 + 7) / 15);
    for (unsigned i = 0; i < bytes; ++i)
        port<Byte>(ram + offset + i) = Byte(128 + ((short(int(pcm[i]) - 128) * scale) >> 8));
}

void pcmGain(Byte volume) noexcept {
    if (dacVolume == volume) return;
    // Two nibble lookups keep the Z80 loop constant-time. Only the 32-byte
    // table for the current level occupies sound RAM. Unity is bit-exact.
    struct Lookup {
        Byte values[16][32]{};
        constexpr Lookup() {
            for (int v = 0; v < 16; ++v) {
                for (int n = 0; n < 16; ++n) {
                    values[v][n] = Byte((n * v + 7) / 15);
                    values[v][16 + n] = Byte(128 + ((n - 8) * 16 * v) / 15);
                }
            }
        }
    };
    static constexpr Lookup table{};
    dacVolume = volume;
    Access access;
    for (unsigned i = 0; i < 32; ++i)
        port<Byte>(ram + low + i) = table.values[volume][i];
}

void play(Word offset, Word bytes, Byte wait, Pan direction, Byte volume) noexcept {
    pcmGain(volume);
    port<Byte>(ram + address) = Byte(offset);
    port<Byte>(ram + address + 1) = Byte(offset >> 8);
    port<Byte>(ram + count) = Byte(bytes);
    port<Byte>(ram + count + 1) = Byte(bytes >> 8);
    port<Byte>(ram + delay) = wait;
    if (++command == port<Byte>(ram + complete)) ++command;
    port<Byte>(ram + request) = command;
    Fm(9).set(0xb4, Byte(direction));
    write(0, 0x2a, 128);
    write(0, 0x2b, 0x80);
    playing = true;
    resume();
}

bool finished() noexcept {
    Access access;
    return port<Byte>(ram + complete) == command;
}

void stop() noexcept {
    pause();
    playing = false;
    write(0, 0x2b, 0);
    Fm(9).set(0xb4, 0);
}
}
