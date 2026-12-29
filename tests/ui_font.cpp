#include "Check.hpp"
#include "../src/modules/ui/Font.hpp"
#include <cmath>
#include <limits>

using namespace Alpha::Engine;

namespace {
struct ResourcesStub {
    std::uint64_t epoch{1}, version{1};
    int reads{};
    std::string path;
    std::string descriptor =
        "info face=\"Demo size=99\" size=10\n"
        "common lineHeight=10 scaleW=100 scaleH=50 pages=1 packed=0\n"
        "page id=0 file=\"Atlas one.png\"\n"
        "chars count=4\n"
        "char id=32 x=0 y=0 width=0 height=0 xoffset=0 yoffset=0 xadvance=6 page=0\n"
        "char id=65 x=5 y=1 width=6 height=10 xoffset=0 yoffset=0 xadvance=6 page=0\n"
        "char id=1040 x=11 y=1 width=6 height=10 xoffset=0 yoffset=0 xadvance=6 page=0\n"
        "char id=63 x=17 y=1 width=6 height=10 xoffset=0 yoffset=0 xadvance=6 page=0\n"
        "kernings count=1\nkerning first=65 second=1040 amount=-1\n";

    static bool read(void* context, const char* path, Receive receive, void* token) noexcept {
        auto& r = *static_cast<ResourcesStub*>(context);
        ++r.reads;
        r.path = path;
        receive(token, r.descriptor.data(), r.descriptor.size(), r.version);
        return true;
    }
};
bool close(float x, float y) { return std::abs(x - y) < 0.0001f; }
}

int main() {
    ResourcesStub resources;
    Host host{};
    host.context = &resources;
    host.readResource = &ResourcesStub::read;
    host.assetEpoch = [](void* p) noexcept { return static_cast<ResourcesStub*>(p)->epoch; };
    UI::Fonts cache;
    std::vector<OverlayQuad> output;
    OverlayQuad box{2, 10, 20, 21, 30};
    box.color = 0x12345678;
    auto draw = [&](std::string_view text, std::string_view align = "center", float size = 10.f) {
        return cache.draw(host, output, box, {}, text, size, align);
    };
    MUST(draw("AА"));
    CHECK(resources.path == "ui/FiraSans.fnt");
    CHECK(output.size() == 2 && output[0].x == 15 && output[1].x == 20);
    CHECK(output[0].y == 30 && output[0].width == 6 && output[0].height == 10);
    CHECK(output[1].window == 2 && output[1].color == box.color && close(output[1].u, .11f));
    auto* first = output[0].texture;
    CHECK(std::string_view(first) == "ui/Atlas one.png");

    // A colour boundary must not change positions, including after a space
    // or a UTF-8 glyph. Use fractional columns at the editor's two small scales.
    for (const float pitch : {6.75f, 8.1f}) {
        const float origin = 13.75f;
        auto run = [&](int column, std::string_view text, float step) {
            OverlayQuad area{2, origin + column * pitch, 2, 1000, 15};
            return cache.draw(host, output, area, {}, text, 10, "left", false, step);
        };
        output.clear();
        MUST(run(0, "AАAAА", pitch));
        CHECK(output.size() == 5);
        const auto full = output;
        output.clear();
        MUST(run(0, "AА", pitch));
        MUST(run(2, "AAА", pitch));
        CHECK(output.size() == full.size());
        for (unsigned i = 0; i < full.size(); ++i) {
            CHECK(output[i].x == std::round(origin + i * pitch) && output[i].x == full[i].x);
            CHECK(output[i].y == 4 && output[i].width == 6 && output[i].height == 10);
            CHECK(close(output[i].du, .06f) && close(output[i].dv, .2f));
        }
        output.clear();
        MUST(run(0, "A А", pitch));
        CHECK(output.size() == 2 && output.back().x == std::round(origin + 2 * pitch));
        output.clear();
        MUST(run(0, std::string(110, 'A'), pitch));
        CHECK(output.size() == 110 && output.back().x == std::round(origin + 109 * pitch));
        CHECK_ERROR(run(0, "A", -pitch));
        CHECK_ERROR(run(0, "A", std::numeric_limits<float>::quiet_NaN()));
    }
    output.clear();
    MUST(cache.draw(host, output, {2, 0, 0, 14, 30}, {}, "AАA", 10, "left", true, 8.1f));
    CHECK(output.size() == 3 && output[0].y == 0 && output[1].y == 10 && output[2].y == 20);

    output.clear();
    MUST(draw("A\r\n🌊", "right"));
    CHECK(resources.reads == 1 && output.size() == 2);
    CHECK(output[0].x == 25 && output[0].y == 25 && output[1].y == 35);
    CHECK(close(output[1].u, .17f));

    box.width = 4;
    box.height = 10;
    output.clear();
    MUST(draw("A", "center", 20));
    CHECK(output.size() == 1 && output[0].x == 10 && output[0].width == 4);
    CHECK(close(output[0].u, .07f) && close(output[0].du, .02f));
    CHECK(close(output[0].v, .07f) && close(output[0].dv, .10f));
    CHECK_ERROR(draw("A\n\xC0\x80"));
    CHECK_ERROR(draw("\xED\xA0\x80"));
    CHECK_ERROR(draw("\xF0\x9F"));
    CHECK_ERROR(draw("A", "unknown"));
    CHECK_ERROR(draw("A", "left", std::numeric_limits<float>::quiet_NaN()));
    CHECK(output.size() == 1);

    ++resources.epoch;
    resources.descriptor.replace(resources.descriptor.find("Atlas one"), 9, "Atlas two");
    MUST(draw("A"));
    CHECK(resources.reads == 2 && std::string_view(output.back().texture) == "ui/Atlas one.png");
    ++resources.epoch;
    ++resources.version;
    MUST(draw("A"));
    CHECK(std::string_view(output.back().texture) == "ui/Atlas two.png");
    CHECK(std::string_view(first) == "ui/Atlas one.png");
    ++resources.epoch;
    ++resources.version;
    resources.descriptor.replace(resources.descriptor.find("x=5"), 3, "x=99");
    CHECK_ERROR(draw("A"));
    resources.descriptor.replace(resources.descriptor.find("x=99"), 4, "x=5");
    resources.descriptor.replace(resources.descriptor.find("Atlas two"), 9, "../atlas");
    CHECK_ERROR(draw("A"));
    host.readResource = nullptr;
    CHECK_ERROR(draw("A"));
}
