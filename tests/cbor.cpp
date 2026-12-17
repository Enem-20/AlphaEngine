#include "Check.hpp"
#include <Alpha/Engine/Formats.hpp>
#include <cmath>
#include <limits>

using namespace Alpha::Engine;
using Alpha::Json::Array;
using Alpha::Json::Object;
using namespace std::string_literals;

static void checkWire(const Value& expected, const std::string& bytes) {
    CHECK(MUST(encodeDocument(expected, "cbor")) == bytes);
    CHECK(MUST(decodeDocument(bytes, "cbor")) == expected);
}

static void textBlocks() {
    auto verify = [](const std::string& text, bool valid) {
        std::string bytes;
        if (text.size() < 24) bytes += static_cast<char>(0x60 + text.size());
        else {
            bytes += '\x78';
            bytes += static_cast<char>(text.size());
        }
        bytes += text;
        if (valid) checkWire(text, bytes);
        else {
            const auto encoded = encodeDocument(text, "cbor");
            const auto decoded = decodeDocument(bytes, "cbor");
            CHECK(!encoded && encoded.error() == "Invalid CBOR UTF-8");
            CHECK(!decoded && decoded.error() == "Invalid CBOR UTF-8");
        }
    };

    for (std::size_t n = 0; n <= 128; ++n) {
        const std::string prefix(n, 'x');
        verify(prefix, true);
        verify(prefix + "\xc2\x80\xe0\xa0\x80\xf4\x8f\xbf\xbf" + std::string(96, '\0'), true);
        verify(prefix + '\x80' + std::string(96, 'y'), false);
        verify(prefix + "\xed\xa0\x80", false);
        verify(prefix + "\xf4\x90\x80\x80", false);
        verify(prefix + "\xf0\x9f\x92", false);
    }
    CHECK_ERROR(decodeDocument("\x7f\x78\x20"s + std::string(31, 'x') + "\xc3\x61\xbc\xff", "cbor"));
}

int main() {
    textBlocks();
    checkWire(Object{{"a", 1}, {"b", Array{2, 3}}}, "\xa2\x61\x61\x01\x61\x62\x82\x02\x03"s);
    checkWire(Array{false, true, nullptr}, "\x83\xf4\xf5\xf6"s);
    checkWire(0, "\x00"s);
    checkWire(23, "\x17"s);
    checkWire(24, "\x18\x18"s);
    checkWire(-100, "\x38\x63"s);
    checkWire(1000, "\x19\x03\xe8"s);
    checkWire(1'000'000, "\x1a\x00\x0f\x42\x40"s);
    checkWire(UINT64_MAX, "\x1b\xff\xff\xff\xff\xff\xff\xff\xff"s);
    checkWire(INT64_MIN, "\x3b\x7f\xff\xff\xff\xff\xff\xff\xff"s);
    checkWire(1.1, "\xfb\x3f\xf1\x99\x99\x99\x99\x99\x9a"s);
    checkWire(100000.0, "\xfa\x47\xc3\x50\x00"s);
#if defined(__STDCPP_FLOAT16_T__) && __has_include(<stdfloat>)
    checkWire(1.5, "\xf9\x3e\x00"s);
    checkWire(-0.0, "\xf9\x80\x00"s);
#endif
    checkWire("\xc3\xbc", "\x62\xc3\xbc"s);
    checkWire("x\0y"s, "\x63x\0y"s);

    auto decode = [](const std::string& bytes) { return MUST(decodeDocument(bytes, "cbor")); };
    CHECK(decode("\xf9\x3e\x00"s) == Value(1.5));
    CHECK(decode("\xf9\x00\x01"s) == Value(0x1p-24));
    const auto zero = decode("\xf9\x80\x00"s);
    CHECK(zero.getIf<double>() && std::signbit(*zero.getIf<double>()));
    CHECK(decode("\xfa\x47\xc3\x50\x00"s) == Value(100000.0));
    CHECK(decode("\x7f\x65strea\x64ming\xff"s) == Value("streaming"));
    const Value indefinite = Object{{"a", Array{1, 2}}};
    CHECK(decode("\xbf\x61\x61\x9f\x01\x02\xff\xff"s) == indefinite);

    for (const auto& invalid : {
             ""s, "\x00\x00"s, "\x19\x01"s, "\x1c"s, "\xff"s, "\x9f\x01"s,
             "\x3b\x80\x00\x00\x00\x00\x00\x00\x00"s, "\x9b\xff\xff\xff\xff\xff\xff\xff\xff"s,
             "\x7b\xff\xff\xff\xff\xff\xff\xff\xff"s, "\x62\xc0\xaf"s, "\x7f\x61\xc3\x61\xbc\xff"s,
             "\xa1\x00\x01"s, "\xa2\x61\x61\x01\x61\x61\x02"s, "\xbf\x61\x61\xff"s,
             "\x41\x00"s, "\xc0\x60"s, "\xf7"s, "\xf9\x7c\x00"s, "\xfa\x7f\xc0\x00\x00"s,
             std::string(Alpha::Json::maxDepth + 1, '\x81') + '\xf6'}) {
        CHECK_ERROR(decodeDocument(invalid, "cbor"));
    }
    CHECK_ERROR(encodeDocument("\xed\xa0\x80", "cbor"));
    CHECK_ERROR(encodeDocument(Object{{"\x80", 1}}, "cbor"));
    CHECK_ERROR(encodeDocument(std::numeric_limits<double>::infinity(), "cbor"));
}
