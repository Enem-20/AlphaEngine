#include "Check.hpp"
#include <Alpha/Engine/detail/WorldDelta.hpp>
#include <algorithm>
#include <vector>

namespace {
using Delta = Alpha::Engine::detail::WorldDelta;
using Bytes = std::vector<unsigned char>;

Bytes roundTrip(const Bytes& base, const Bytes& value) {
    const unsigned size = Delta::size(base, value);
    CHECK((size == 0) == (base == value));
    CHECK(size <= value.size() + base.size() + 16);
    Bytes patch(size), result(value.size(), 0xcc);
    MUST(Delta::encode(base, value, patch));
    MUST(Delta::apply(base, patch, result));
    CHECK(result == value);
    Bytes stage(value.size() + 2, 0xe7);
    auto dest = std::span(stage).subspan(1, value.size());
    MUST(Delta::applyToScratch(base, patch, dest));
    CHECK(std::equal(dest.begin(), dest.end(), value.begin()));
    CHECK(stage.front() == 0xe7 && stage.back() == 0xe7);
    return patch;
}

void boundaries() {
    Bytes base(256, 0x55), value = base;
    value[5] = 7;
    value[200] = 8;
    auto patch = roundTrip(base, value);
    CHECK(patch.size() == 7);
    Bytes scratch(patch.size() + 2, 0xa5);
    auto out = std::span(scratch).subspan(1, patch.size());
    CHECK_ERROR(Delta::encode(base, value, out.first(out.size() - 1)));
    CHECK_ERROR(Delta::encode(base, value, std::span(scratch).first(out.size() + 1)));
    scratch.front() = 0xa5;
    MUST(Delta::encode(base, value, out));
    CHECK(scratch.front() == 0xa5 && scratch.back() == 0xa5);
    CHECK_ERROR(Delta::encode(base, value, std::span(base).first(patch.size())));
    CHECK_ERROR(Delta::encode(base, value, std::span(value).first(patch.size())));
    CHECK_ERROR(Delta::apply(base, patch, base));
    CHECK_ERROR(Delta::apply(base, {}, out));
    CHECK_ERROR(Delta::encode(base, base, out));
    MUST(Delta::apply(base, {}, base));
    CHECK(base == Bytes(256, 0x55));

    const Bytes guard(value.size() + 2, 0xee);
    Bytes data = guard;
    auto dest = std::span(data).subspan(1, value.size());
    CHECK_ERROR(Delta::apply(base, patch, dest.first(dest.size() - 1)));
    CHECK_ERROR(Delta::apply(base, patch, std::span(data).subspan(1)));
    for (unsigned i = 1; i < patch.size(); ++i)
        CHECK_ERROR(Delta::apply(base, std::span(patch).first(i), dest));
    auto extra = patch;
    extra.push_back(0);
    CHECK_ERROR(Delta::apply(base, extra, dest));
    CHECK(data == guard);
    MUST(Delta::apply(base, patch, dest));
    CHECK(data.front() == guard.front() && data.back() == guard.back());
    CHECK(std::memcmp(dest.data(), value.data(), value.size()) == 0);
}

void malformed() {
    const Bytes base{1, 2, 3, 4}, guard(4, 0xee);
    Bytes out = guard;
    const Bytes invalid[]{
        {0, 0x80},                             // No edit.
        {0, 0x01, 7},                          // Missing final flag.
        {0, 0x81},                             // Missing literal.
        {5, 0x81, 7},                          // Prefix exceeds base.
        {3, 0x82, 7, 8},                       // Replacement exceeds base.
        {0, 0xc0, 5},                          // Deletion exceeds base.
        {0, 0xc1, 1, 7},                       // Resize with the same length.
        {0, 0xbf, 1, 7},                       // Noncanonical extended count.
        {0x80, 0, 0x81, 7},                    // Overlong zero.
        {0xff, 0xff, 0xff, 0xff, 16, 0x81, 7}, // Count does not fit unsigned.
        {0, 0xff, 0xff, 0xff, 0xff, 0xff, 15, 0},
        {0, 1, 7, 0, 0x81, 8},                // Adjacent edits without a gap.
    };
    for (const auto& patch : invalid) {
        CHECK_ERROR(Delta::apply(base, patch, out));
        CHECK(out == guard);
        Bytes stage(6, 0xee);
        CHECK_ERROR(Delta::applyToScratch(base, patch, std::span(stage).subspan(1, 4)));
        CHECK(stage.front() == 0xee && stage.back() == 0xee);
    }
}

void ranges() {
    roundTrip({}, {});
    roundTrip({0, 1, 0}, {0, 1, 0});
    for (unsigned keep : {0u, 1u, 2u, 3u, 126u, 127u, 128u, 129u}) {
        for (unsigned put : {1u, 2u, 3u, 4u, 5u, 62u, 63u}) {
            Bytes base(keep + put + 5, 0);
            auto value = base;
            std::fill_n(value.begin() + keep, put, 1);
            value.back() = 2;
            auto patch = roundTrip(base, value);
            CHECK(patch.size() == 2 + put + 3 + (keep >= 128) + (put >= 63));
            Bytes shortBuffer(patch.size(), 0xba);
            CHECK(Delta::tryEncode(base, value, std::span(shortBuffer).first(patch.size() - 1)) == ~0u);
            CHECK(shortBuffer.back() == 0xba);
        }
    }
    for (unsigned n : {1u, 62u, 63u, 64u, 127u, 128u, 16383u, 16384u, 65537u}) {
        Bytes base(n, 0x3d), value(n, 0xac);
        CHECK(roundTrip(base, value).size() <= n + 5);
        CHECK(roundTrip({}, value).size() <= n + 6);
        CHECK(roundTrip(base, {}).size() <= 5);
        value = base;
        value.push_back(3);
        CHECK(roundTrip(base, value).size() <= 6);
        CHECK(roundTrip(value, base).size() <= 5);
    }
    Bytes base(4096);
    for (unsigned i = 0; i < base.size(); ++i) base[i] = static_cast<unsigned char>(i);
    auto value = base;
    value.reserve(base.size() + 9);
    value.insert(value.begin() + 200, 9, 0xff);
    value.erase(value.begin() + 3000, value.begin() + 3009);
    value.back() ^= 1;
    CHECK(roundTrip(base, value).size() <= 23);
    CHECK(roundTrip(value, base).size() <= 23);
    value = base;
    value.erase(value.begin() + 128, value.begin() + 1024);
    value.insert(value.begin() + 128, {0, 1, 2});
    CHECK(roundTrip(base, value).size() <= 10);
}

void varied() {
    unsigned seed = 34;
    auto next = [&] {
        seed = seed * 1664525u + 1013904223u;
        return seed >> 8;
    };
    for (unsigned i = 0; i < 2000; ++i) {
        const unsigned mask = i % 3 == 0 ? 255 : i % 3 == 1 ? 3 : 1;
        Bytes base(next() % 512);
        for (auto& b : base) b = static_cast<unsigned char>(next() & mask);
        auto value = base;
        for (unsigned j = 0; j < 8; ++j) {
            const auto pos = next() % (value.size() + 1);
            if (pos == value.size() || next() % 2)
                value.insert(value.begin() + pos, next() % 12, static_cast<unsigned char>(next() & mask));
            else
                value.erase(value.begin() + pos, value.begin() + pos + next() % (value.size() - pos + 1));
        }
        roundTrip(base, value);
        roundTrip(value, base);
    }
}
} // namespace

int main() {
    ranges();
    boundaries();
    malformed();
    varied();
}
