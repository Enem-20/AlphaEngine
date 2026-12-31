#include "NoAllocations.hpp"
#include <Alpha/Engine/TextStream.hpp>

using Alpha::Engine::TextStream;

namespace {
constexpr auto label = [] {
    TextStream<10> out;
    out << "HP " << -42 << ' ' << true << ' ' << false;
    return out;
}();
static_assert(label && label.view() == "HP -42 1 0" && label.size() == label.capacity());
static_assert(label.c_str()[label.size()] == '\0');
static_assert(std::is_trivially_copyable_v<decltype(label)>);

constexpr bool read() {
    TextStream<24> in(label.view());
    std::string_view key;
    int value{};
    bool first{}, second{true};
    in >> key >> value >> first >> second;
    if (!in || !in.eof() || key != "HP" || value != -42 || !first || second) return false;
    in << "\t +8,\r\nabc";
    char comma{};
    in >> value >> comma >> key;
    return in && in.eof() && value == 8 && comma == ',' && key == "abc";
}

template<class T> constexpr bool limits() {
    constexpr T low = std::numeric_limits<T>::min(), high = std::numeric_limits<T>::max();
    TextStream<42> data;
    data << low << ' ' << high;
    T a{}, b{};
    data >> a >> b;
    return data && data.eof() && a == low && b == high;
}

template<class T> constexpr bool rejects(const char* text) {
    TextStream<32> in(text);
    T value{1};
    in >> value;
    return in.fail() && value == 1;
}

constexpr bool errors() {
    TextStream<4> text;
    text << 'x' << 1000 << 'y';
    if (text || text.view() != "x" || text.c_str()[1]) return false;
    text.clear();
    text << "xy" << text.view();
    if (!text.good() || text.view() != "xyxy") return false;
    std::string_view token;
    text >> token;
    if (!text || !text.eof() || token != "xyxy") return false;
    char c = 'z';
    text >> c;
    if (!text.fail() || !text.eof() || c != 'z') return false;
    text.clear();
    text << nullptr;
    return text.fail() && text.view().empty() && text.c_str()[0] == 0;
}

static_assert(read() && errors());
static_assert(limits<signed char>() && limits<unsigned char>() && limits<short>() && limits<unsigned short>());
static_assert(limits<int>() && limits<unsigned>() && limits<long>() && limits<unsigned long>());
static_assert(limits<long long>() && limits<unsigned long long>());
static_assert(rejects<int>("+") && rejects<int>("-") && rejects<int>(" x") && rejects<bool>("2"));
static_assert(rejects<unsigned>("-1") && rejects<unsigned char>("256") && rejects<signed char>("-129"));
static_assert(rejects<long long>("-9223372036854775809") && rejects<long long>("9223372036854775808"));
static_assert(rejects<unsigned long long>("18446744073709551616"));
static_assert(TextStream<0>{""}.good() && TextStream<0>{"x"}.fail());
}

int main() {
    test::withoutAllocations([] {
        CHECK(read() && errors());
        for (int i = -32768; i <= 32767; ++i) {
            TextStream<6> text;
            text << i;
            short result{};
            text >> result;
            CHECK(text && text.eof() && result == i);
        }
    });
}
