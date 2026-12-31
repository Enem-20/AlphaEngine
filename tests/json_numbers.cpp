#include "Check.hpp"
#include <Alpha/Json/Json.hpp>

#include <limits>
#include <string_view>

int main() {
    const Alpha::Json::Codec codec;
    auto parse = [&](std::string_view input) {
        return std::get<double>(MUST(codec.parse(input)).data);
    };
    CHECK(parse(std::string_view{"-2.75e3", 5}) == -2.75);
    CHECK(parse("1." + std::string(90, '0') + "e+2") == 100.);
    CHECK(parse("1.7976931348623157e308") == std::numeric_limits<double>::max());
    CHECK(parse("5e-324") == std::numeric_limits<double>::denorm_min());
    CHECK(parse("0e-500") == 0.);
    for (auto invalid : {"1e309", "-1e309", "1e-500", "1.", "1.e2", "1e+", "0.1x"})
        CHECK_ERROR(codec.parse(invalid));
}
