#include "LibC.h"
#include "math.h"
#include "LuaPort.h"
#include <stdint.h>
#include <stdio.h>

double floor(double x) {
    if (!(x > -0x1p52 && x < 0x1p52)) return x;
    const double truncated = (int64_t)x;
    return truncated > x ? truncated - 1 : truncated;
}

static double integerPower(double base, unsigned n) {
    double result = 1;
    while (n) {
        if (n & 1) result *= base;
        base *= base;
        n >>= 1;
    }
    return result;
}

double pow(double base, double exponent) {
    if (exponent == 0 || base == 1) return 1;
    if (base == 0) return exponent > 0 ? 0 : __builtin_inf();
    if (exponent != exponent || base != base) return __builtin_nan("");
    if (exponent < 0) return pow(1.0 / base, -exponent);
    if (exponent < 0x1p32 && exponent == (unsigned)exponent)
        return integerPower(base, (unsigned)exponent);
    double sign = 1;
    if (base < 0) {
        if (exponent != floor(exponent)) return __builtin_nan("");
        base = -base;
        if (exponent < 0x1p53 && ((uint64_t)exponent & 1)) sign = -1;
    }
    if (!__builtin_isfinite(base)) return sign * __builtin_inf();
    if (base == 1) return sign;
    int binary = 0;
    if (base < 0x1p-1022) {
        base *= 0x1p52;
        binary -= 52;
    }
    union { uint64_t bits; double value; } normalized = { .value = base };
    binary += (int)(normalized.bits >> 52) - 1023;
    normalized.bits = (normalized.bits & 0xfffffffffffffULL) | (1023ULL << 52);
    if (normalized.value > 1.4142135623730951) {
        normalized.value *= 0.5;
        ++binary;
    }
    const double t = (normalized.value - 1) / (normalized.value + 1);
    double logarithm = t;
    double term = t;
    for (unsigned k = 3; k <= 21; k += 2) {
        term *= t * t;
        logarithm += term / k;
    }
    const double ln2 = 0.6931471805599453;
    const double x = (binary + 2 * logarithm / ln2) * exponent;
    if (x >= 1024) return sign * __builtin_inf();
    if (x < -1075) return sign * 0.0;
    const int k = (int)floor(x + 0.5);
    const double residual = (x - k) * ln2;
    double result = 1;
    for (int i = 14; i; --i) result = 1 + result * residual / i;
    if (k == 1024) return sign * (result * 2) * 0x1p1023;
    if (k < -1022) return sign * (result * integerPower(.5, -1022 - k)) * 0x1p-1022;
    return sign * result * integerPower(k < 0 ? .5 : 2, k < 0 ? -k : k);
}

double strtod(const char* text, char** end) {
    const char* p = text;
    while (isspace((unsigned char)*p)) ++p;
    const int negative = *p == '-';
    if (*p == '+' || *p == '-') ++p;
    int power = 0, decimal = 0, any = 0;
    double result = 0;
    for (;;) {
        if (*p == '.' && !decimal) decimal = 1;
        else if (isdigit((unsigned char)*p)) {
            any = 1;
            if (result < 1e16) result = result * 10 + (*p - '0');
            else ++power;
            power -= decimal;
        } else break;
        ++p;
    }
    if (!any) {
        *end = (char*)text;
        return 0;
    }
    if (*p == 'e' || *p == 'E') {
        const char* e = p + 1;
        const int minus = *e == '-';
        if (*e == '-' || *e == '+') ++e;
        if (isdigit((unsigned char)*e)) {
            int exponent = 0;
            do {
                if (exponent < 1000000) exponent = exponent * 10 + (*e - '0');
                ++e;
            } while (isdigit((unsigned char)*e));
            power += minus ? -exponent : exponent;
            p = e;
        }
    }
    *end = (char*)p;
    if (result && power > 0) result *= integerPower(10, power);
    if (power < -308) {
        result /= 1e308;
        power += 308;
    }
    if (power < 0) result /= integerPower(10, -power);
    return negative ? -result : result;
}

void alphaLuaNumberString(char* output, double value) {
    if (value < 0) { *output++ = '-'; value = -value; }
    if (!__builtin_isfinite(value)) { strcpy(output, value != value ? "nan" : "inf"); return; }
    if (value < 0x1p32 && value == (unsigned)value) {
        sprintf(output, "%u", (unsigned)value);
        return;
    }
    int exponent = 0;
    while (value >= 10) { value /= 10; ++exponent; }
    while (value < 1) { value *= 10; --exponent; }
    value += 5e-14;
    if (value >= 10) { value /= 10; ++exponent; }
    const int scientific = exponent < -4 || exponent >= 14;
    const int point = scientific ? 1 : 1 + exponent;
    if (point <= 0) {
        *output++ = '0';
        *output++ = '.';
        for (int i = point; i < 0; ++i) *output++ = '0';
    }
    for (int i = 0; i < 14; ++i) {
        if (i == point && point > 0) *output++ = '.';
        const unsigned digit = (unsigned)value;
        *output++ = '0' + digit;
        value = (value - digit) * 10;
    }
    if (point < 14) {
        while (output[-1] == '0') --output;
        if (output[-1] == '.') --output;
    }
    if (scientific) sprintf(output, "e%c%02d", exponent < 0 ? '-' : '+', abs(exponent));
    else *output = 0;
}
