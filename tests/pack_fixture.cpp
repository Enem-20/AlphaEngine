#include "../src/tools/pack/Pack.hpp"
#include <bit>
#include <map>
#include <format>

namespace {
using namespace pack;

void write(const fs::path& p, View bytes) {
    if (!Alpha::IO::OutputFile(p, Alpha::IO::binary).write(bytes.data(), bytes.size())) error("Fixture write failed");
}

void fixture() {
    fs::create_directories("media");
    fs::create_directories("shaders");
    for (auto name :
         {"shaders/test.slang", "graphics.json", "ignored.shade", "empty", "media-folder", "media.attr", "media2"})
        write(name, "");
    write(u8"ёжик", "");
    write("asset5458664af9f", "a");
    write("asset526efca37ae", "b");
    Bytes raw;
    for (int i = 0; i < 18001; ++i)
        raw += char(i % 251);
    write("media/large.raw", raw);
    write("media/test.material.json",
          R"({"pixels":["abcde"],"palette":{"a":"#f03d0a","b":null,"c":"#713ba07f","d":"#00000080","e":"#f03d0aff"}})");
    Bytes legacy;
    u32(legacy, 0x123456);
    u16(legacy, 0x8000 | 30 | (7 << 5) | (1 << 10));
    u16(legacy, 0);
    Bytes old = "AMT1";
    u16(old, 2);
    u16(old, 1);
    u32(old, crc(legacy));
    u32(old, 0x88aa11);
    u32(old, 1);
    write("media/old.amaterial", old + legacy);
    Bytes bad = "AMT2";
    u16(bad, 1);
    u16(bad, 1);
    u32(bad, 1);
    u32(bad, 0xffffff);
    u32(bad, 0);
    u16(bad, 1);
    write("media/invalid.amaterial", bad + "abcd\1");
    for (int side : {16, 17}) {
        std::string keys, pixels;
        for (int i = 0; i < side * side; ++i) {
            auto key = std::format("\\u{:04x}", 256 + i);
            if (i) keys += ',';
            keys += std::format("\"{}\":\"#{:06x}c8\"", key, i);
            if (i % side == 0) pixels += i ? "\",\"" : "\"";
            pixels += key;
        }
        write(std::format("media/grid{}.material.json", side), "{\"pixels\":[" + pixels + "\"],\"palette\":{" + keys +
                                                                   "},\"colors\":[\"#55aa00\"],\"tint\":\"#8080ff\"}");
    }
    for (int i = 0; i < 156; ++i)
        write("item-" + std::to_string(i), Bytes(1, char(i)));
}

struct Archive {
    Bytes data;
    std::map<std::string, U32> offsets;
    explicit Archive(const char* path) {
        auto raw = read(path);
        if (raw.size() % 2048) error("Invalid block size");
        for (unsigned i = 0; i < raw.size(); i += 2048) {
            auto block = View(raw).substr(i, 2044);
            if (crc(block) != dword(raw, i + 2044)) error("Invalid CRC");
            data += block;
        }
        if (!data.starts_with("APK2") || dword(data, 4) > data.size()) error("Invalid APK2");
        for (unsigned i = 0; i < dword(data, 8); ++i) {
            unsigned p = 16 + i * 20;
            auto name = data.substr(dword(data, p + 4), dword(data, p + 8));
            if (dword(data, p) != hash(name)) error("Incorrect asset hash");
            offsets[name] = p;
        }
    }
    Bytes get(const std::string& name) {
        auto i = offsets.find(name);
        if (i == offsets.end()) error("Missing " + name);
        auto p = i->second;
        return data.substr(dword(data, p + 12), dword(data, p + 16));
    }
};

void corrupt() {
    Archive archive("assets.pak");
    auto& data = archive.data;
    auto raw = read("assets.pak");
    auto pos = dword(data, archive.offsets["media/large.raw"] + 12) + 10000;
    write("short.pak", View(raw).substr(0, raw.size() - 1));
    raw[pos + 4 * (pos / 2044)] ^= 1;
    write("broken.pak", raw);
    auto count = dword(data, 8);
    if (count != 169 || hash("asset5458664af9f") != hash("asset526efca37ae")) error("Unexpected index");
    for (unsigned n : {16, 17}) {
        auto image = archive.get("media/grid" + std::to_string(n) + ".amaterial");
        if (!image.starts_with("AMT2") || word(image, 4) != n || word(image, 6) != n ||
            crc(View(image).substr(20)) != dword(image, 8) || word(image, 24) != (n == 16 ? 256 : 0) ||
            image.size() != 26 + 4 * n * n + (n == 16 ? 256 : 0))
            error("Palette boundary");
    }
    auto order = 16 + count * 20;
    auto at = [&](int i) { return 16 + 20 * dword(data, order + 4 * i); };
    auto put = [&](unsigned i, U32 n) {
        Bytes b;
        u32(b, n);
        data.replace(i, 4, b);
    };
    put(at(0) + 4, 16);
    put(at(1) + 8, 0);
    put(at(2) + 8, ~0u);
    put(at(3) + 12, dword(data, 12) - 1);
    put(at(4) + 16, ~0u);
    data[dword(data, at(5) + 4) + 1] = 0;
    data[at(6)] ^= 1;
    put(order + 28, count);
    Bytes bad;
    for (unsigned i = 0; i < data.size(); i += 2044) {
        auto block = View(data).substr(i, 2044);
        bad += block;
        u32(bad, crc(block));
    }
    write("bad-index.pak", bad);
}

void materials() {
    Archive full("assets.pak"), compact("compact.pak");
    unsigned materialEnd = 0, otherBegin = compact.data.size();
    for (auto& [name, record] : compact.offsets) {
        auto base = dword(compact.data, record + 12);
        if (name.ends_with(".amaterial"))
            materialEnd = std::max(materialEnd, base + dword(compact.data, record + 16));
        else
            otherBegin = std::min(otherBegin, base);
    }
    if (materialEnd > otherBegin) error("Scattered PS1 materials");
    auto base = [&](const char* name) { return dword(compact.data, compact.offsets.at(name) + 12); };
    if (base("materials/crystal.png.amaterial") >= base("materials/ship.amaterial") ||
        base("materials/ship.amaterial") >= base("materials/star.amaterial"))
        error("Incorrect PS1 scene texture order");
    auto slope = full.get("slope.fbx.amodel");
    if (!slope.starts_with("AMO1") || dword(slope, 4) != 3 || dword(slope, 8) != 3 ||
        std::bit_cast<float>(dword(slope, 12)) != 3.f || slope != compact.get("slope.fbx.amodel") ||
        compact.offsets.contains("slope.fbx") || full.get("slope.fbx") != read("assets/slope.fbx"))
        error("Packed FBX mismatch");
    auto mesh = full.get("concave.obj.amodel");
    if (!mesh.starts_with("AMO1") || dword(mesh, 4) != 5 || dword(mesh, 8) != 9 ||
        mesh != compact.get("concave.obj.amodel") || compact.offsets.contains("concave.obj") ||
        compact.offsets.contains("materials/crystal.png") || full.offsets.contains("materials/ship.material.json") ||
        full.get("concave.obj") != read("assets/concave.obj") ||
        full.get("materials/crystal.png") != read("assets/materials/crystal.png") ||
        full.get("materials/gem.mat") != read("assets/materials/gem.mat"))
        error("Model or source mismatch");
    full.get("materials/ship.amaterial");
    float area = 0;
    for (int i = 0; i < 9; i += 3) {
        auto coord = [&](int j, int k) {
            return std::bit_cast<float>(dword(mesh, 12 + 32 * dword(mesh, 172 + 4 * (i + j)) + 4 * k));
        };
        float cross = (coord(1, 0) - coord(0, 0)) * (coord(2, 1) - coord(0, 1)) -
                      (coord(1, 1) - coord(0, 1)) * (coord(2, 0) - coord(0, 0));
        if (cross <= 0) error("Wrong winding");
        area += cross / 2;
    }
    if (area != 3) error("Triangulation changed area");
    auto texture = "materials/crystal.png.amaterial";
    if (compact.get(texture).size() >= full.get(texture).size()) error("PS1 texture not compacted");
    const auto rows = compact.get("materials/rows.amaterial");
    if (!rows.starts_with("AMT3") || rows.size() != 22 + 12 + 6 ||
        !full.get("materials/rows.amaterial").starts_with("AMT2")) error("Wrong palette row encoding");
    for (auto* a : {&full, &compact}) {
        auto image = a->get(texture);
        if ((!image.starts_with("AMT2") && !(a == &compact && image.starts_with("AMT3"))) ||
            crc(View(image).substr(20)) != dword(image, 8)) error("Invalid PNG texture");
    }
}
}

int packFixture(std::string_view action) {
    if (action == "fixture")
        fixture();
    else if (action == "corrupt")
        corrupt();
    else if (action == "materials")
        materials();
    else
        return 1;
    return 0;
}
