#include <chrono>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <psxgpu.h>

extern "C" {
#include "math_libm.h"
}

namespace std {

chrono::steady_clock::time_point chrono::steady_clock::now() noexcept {
    static unsigned previous{};
    static rep ticks{};
    const auto counter = static_cast<unsigned>(VSync(-1));
    const auto elapsed = counter - previous;
    previous = counter;
    if (elapsed < 0x80000000u) ticks += rep(elapsed) * (GetVideoMode() == MODE_PAL ? 6 : 5);
    return time_point(duration(ticks));
}

double atan2(double y, double x) noexcept { return SDL_uclibc_atan2(y, x); }
double sin(double value) noexcept { return SDL_uclibc_sin(value); }
double cos(double value) noexcept { return SDL_uclibc_cos(value); }
double sqrt(double value) noexcept { return SDL_uclibc_sqrt(value); }
double floor(double value) noexcept { return SDL_uclibc_floor(value); }
double fmod(double x, double y) noexcept { return SDL_uclibc_fmod(x, y); }

ostream& ostream::put(char c) {
    if (good()) putchar(static_cast<unsigned char>(c));
    return *this;
}

ostream& ostream::write(const char* text, streamsize size) {
    if (size < 0 || (!text && size)) setstate(badbit);
    else if (good()) for (streamsize i = 0; i < size; ++i) putchar(static_cast<unsigned char>(text[i]));
    return *this;
}

ostream& ostream::operator<<(double value) {
    if (signbit(value)) {
        put('-');
        value = -value;
    }
    if (isnan(value)) return *this << "nan";
    if (isinf(value)) return *this << "inf";
    if (value == 0) return put('0');
    int exponent = 0;
    while (value >= 10) { value /= 10; ++exponent; }
    while (value < 1) { value *= 10; --exponent; }
    unsigned significand = static_cast<unsigned>(value * 100000 + 0.5);
    if (significand >= 1000000) { significand = 100000; ++exponent; }
    char digits[6];
    for (int i = 6; i > 0; significand /= 10) digits[--i] = char('0' + significand % 10);
    int size = 6;
    while (size > 1 && digits[size - 1] == '0') --size;
    const bool scientific = exponent < -4 || exponent >= 6;
    const int point = scientific ? 1 : exponent + 1;
    if (point < 1) {
        write("0.", 2);
        for (int i = point; i < 0; ++i) put('0');
        write(digits, size);
    } else {
        for (int i = 0; i < point; ++i) put(i < size ? digits[i] : '0');
        if (point < size) put('.').write(digits + point, size - point);
    }
    if (scientific) {
        put('e').put(exponent < 0 ? '-' : '+');
        if (exponent < 0) exponent = -exponent;
        if (exponent < 10) put('0');
        *this << exponent;
    }
    return *this;
}

}
