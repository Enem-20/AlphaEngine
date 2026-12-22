#ifdef PRODUCER
__attribute__((noipa)) float single(unsigned n)
{
    switch (n) {
        case 0: return -0.0f;
        case 1: return 0x1p-149f;
        case 2: return -__builtin_inff();
        case 3: return __builtin_nanf("0x12345");
        case 4: return 0x1.fffffep127f;
        case 5: return 0x1.000001p0f;
        default: return 1.0f / 10.0f;
    }
}

__attribute__((noipa)) double binary(unsigned n)
{
    switch (n) {
        case 0: return -0.0;
        case 1: return -0x1p-1074;
        case 2: return __builtin_inf();
        case 3: return __builtin_nan("0x123456789abc");
        case 4: return 0x1.fffffffffffffp1023;
        case 5: return 0x1.00000000000018p0;
        default: return 1.0 / 10.0;
    }
}

__attribute__((noipa)) long double extended(unsigned n)
{
    switch (n) {
        case 0: return -0.0L;
        case 1: return __LDBL_DENORM_MIN__;
        case 2: return -__builtin_infl();
        case 3: return __builtin_nanl("0x12345");
        case 4: return __LDBL_MAX__;
        default: return 1.0L + __LDBL_EPSILON__;
    }
}

double folded(double x) { return x * x + 0.125; }

#ifdef __DEC32_MANT_DIG__
__attribute__((noipa)) _Decimal32 df32(void) { return 0.1DF + 0.2DF; }
__attribute__((noipa)) _Decimal64 df64(void) { return -1234567890123456.DD; }
__attribute__((noipa)) _Decimal128 df128(void) { return 1234567890123456789012345678901234.DL; }
#endif
#else
float single(unsigned);
double binary(unsigned);
long double extended(unsigned);
double folded(double);
int folding_was_missed(void);

#ifdef __DEC32_MANT_DIG__
_Decimal32 df32(void);
_Decimal64 df64(void);
_Decimal128 df128(void);
#endif

static unsigned f32(float x)
{
    union { float f; unsigned u; } bits = {x};
    return bits.u;
}

static unsigned long long f64(double x)
{
    union { double f; unsigned long long u; } bits = {x};
    return bits.u;
}

int check(void)
{
    if (f32(single(0)) != 0x80000000u) return 1;
    if (f32(single(1)) != 1u) return 2;
    if (f32(single(2)) != 0xff800000u) return 3;
    if ((f32(single(3)) & 0xffbfffffu) != 0x7f812345u) return 4;
    if (f32(single(4)) != 0x7f7fffffu) return 5;
    if (f32(single(5)) != 0x3f800000u) return 6;
    if (f32(single(6)) != 0x3dcccccdu) return 7;

    if (f64(binary(0)) != 0x8000000000000000ull) return 8;
    if (f64(binary(1)) != 0x8000000000000001ull) return 9;
    if (f64(binary(2)) != 0x7ff0000000000000ull) return 10;
    if ((f64(binary(3)) & 0xfff7ffffffffffffull) != 0x7ff0123456789abcull) return 11;
    if (f64(binary(4)) != 0x7fefffffffffffffull) return 12;
    if (f64(binary(5)) != 0x3ff0000000000002ull) return 13;
    if (f64(binary(6)) != 0x3fb999999999999aull) return 14;

    long double zero = extended(0);
    if (zero != 0 || !__builtin_signbit(zero)) return 15;
    long double denorm = extended(1);
    if (denorm <= 0 || denorm != __LDBL_DENORM_MIN__) return 16;
    if (extended(2) != -__builtin_infl()) return 17;
    if (!__builtin_isnan(extended(3))) return 18;
    if (extended(4) != __LDBL_MAX__) return 19;
    if (extended(5) - 1.0L != __LDBL_EPSILON__) return 20;

    if (folded(1.5) != 2.375) return folding_was_missed();
#ifdef __DEC32_MANT_DIG__
    if (df32() != 0.3DF) return 21;
    if (df64() != -1234567890123456.DD) return 22;
    if (df128() != 1234567890123456789012345678901234.DL) return 23;
#endif
    return 0;
}
#include "Entry.h"
#endif
