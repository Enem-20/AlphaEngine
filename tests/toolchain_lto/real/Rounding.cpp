// Generate exact hexadecimal and decimal literals on the host, before either
// compiler under test sees them. The largest numerator exceeds 192 bits.
#include <gmp.h>
#include <cstdio>
#include <initializer_list>
#include <string_view>

namespace {
void generate(int precision, const char* suffix) {
    mpz_t base, lower, nearest, numerator, decimal;
    mpz_inits(base, lower, nearest, numerator, decimal, nullptr);
    mpz_setbit(base, precision - 1);
    for (int offset : {0, 1, 0x2134, 0x5dc1, -1}) {
        if (offset == -1) {
            mpz_mul_ui(lower, base, 2);
            mpz_sub_ui(lower, lower, 1);
        } else
            mpz_add_ui(lower, base, offset);
        for (int shift : {precision, 159, 161, 191, 193}) {
            for (int tail : {-1, 0, 1}) {
                if ((tail == 0) != (shift == precision)) continue;
                mpz_mul_ui(numerator, lower, 2);
                mpz_add_ui(numerator, numerator, 1);
                mpz_mul_2exp(numerator, numerator, shift - precision);
                if (tail < 0) mpz_sub_ui(numerator, numerator, 1);
                if (tail > 0) mpz_add_ui(numerator, numerator, 1);
                mpz_add_ui(nearest, lower, tail > 0 || (tail == 0 && mpz_odd_p(lower)));
                mpz_ui_pow_ui(decimal, 5, shift);
                mpz_mul(decimal, decimal, numerator);
                gmp_printf("static_assert(0x%Zxp-%d%s == 0x%Zxp-%d%s);\n", numerator, shift, suffix, nearest,
                           precision - 1, suffix);
                gmp_printf("static_assert(%Zde-%d%s == 0x%Zxp-%d%s);\n", decimal, shift, suffix, nearest, precision - 1,
                           suffix);
            }
        }
    }
    mpz_clears(base, lower, nearest, numerator, decimal, nullptr);
}
}

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    const bool desktop = std::string_view(argv[1]) != "ps1";
    generate(24, "f");
    generate(53, "");
    generate(desktop ? 64 : 53, "L");
    if (desktop) generate(113, "Q");
    return std::ferror(stdout) != 0;
}
