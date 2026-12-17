#include <Alpha/Engine/GameSlot.hpp>
#include <Alpha/Engine/detail/PackedSlots.hpp>
#include <filesystem>
#include <fstream>
#include <string>

using Alpha::Engine::GameSlot;

namespace {
int multiblock() {
    using namespace Alpha::Engine;
    using detail::PackedSlots;
    static_assert(GameSlot::capacity == 7920 && GameSlot::maxCapacity == 122608);
    constexpr auto name = "LARGE";
    constexpr auto path = "BAALPHA-LARGE.aslot";
    std::string data(GameSlot::maxCapacity, '\0');
    for (unsigned i = 0; i < data.size(); ++i) data[i] = char((i * 29 + 3) & 255);
    auto write = [&](const char* key, unsigned bytes) {
        return PackedSlots::encode(key, bytes, [&](void* target, unsigned available) -> Result<unsigned> {
            if (available < bytes || bytes > data.size()) return fail("Insufficient output");
            std::memcpy(target, data.data(), bytes);
            return bytes;
        });
    };
    auto check = [&](const char* key, unsigned bytes) {
        return PackedSlots::decode(key, [&](const void* value, unsigned size) -> Status {
            if (size != bytes || std::memcmp(value, data.data(), size)) return fail("Save mismatch");
            return {};
        });
    };
    auto blocks = [](unsigned count) {
        std::ifstream stream(path, std::ios::binary | std::ios::ate);
        if (!stream || stream.tellg() != std::streamoff(count * 8192)) return false;
        stream.seekg(3);
        return stream.get() == int(count);
    };
    if (!write(name, GameSlot::capacity) || !blocks(1)) return 20;
    if (!write(name, GameSlot::capacity + 1) || !blocks(2)) return 21;
    if (!write(name, 40000) || !blocks(5) || !check(name, 40000)) return 22;
    if (GameSlot::size(name) != 40000u) return 23;
    unsigned char small[8]{};
    if (GameSlot::read(name, small, sizeof(small)) || small[0]) return 24;
    bool called = false;
    auto reject = [&](void*, unsigned) -> Result<unsigned> { called = true; return fail("Failed encoding"); };
    if (PackedSlots::encode(name, ~0u, reject) || PackedSlots::encode(name, 0, reject) || called) return 25;
    if (PackedSlots::encode(name, 80000, reject) || !called || !check(name, 40000)) return 26;
    if (!write(name, GameSlot::maxCapacity) || !blocks(15) || !check(name, GameSlot::maxCapacity)) return 27;
    if (write(name, GameSlot::maxCapacity + 1) || !check(name, GameSlot::maxCapacity)) return 28;
    constexpr auto key = "game/profile-01.asav";
    if (!write(key, 40000) || !check(key, 40000) || write(key, GameSlot::maxCapacity)) return 29;
    if (!write(key, GameSlot::capacity) || !check(key, GameSlot::capacity)) return 30;
    if (!write(name, 35000) || !blocks(5) || !check(name, 35000)) return 31;
    auto corrupt = [](unsigned offset, unsigned value) {
        std::fstream stream(path, std::ios::binary | std::ios::in | std::ios::out);
        stream.seekp(offset);
        stream.put(static_cast<char>(value));
    };
    for (const auto count : {0u, 1u, 4u, 6u, 16u, 255u}) {
        corrupt(3, count);
        if (GameSlot::size(name) || write(name, 26)) return 32;
    }
    corrupt(3, 5);
    if (!check(name, 35000)) return 33;
    corrupt(267, 0xff);
    if (GameSlot::size(name) || write(name, 26)) return 34;
    corrupt(267, 0);
    corrupt(34000, 0xff);
    if (GameSlot::size(name) || write(name, 26)) return 35;
    return 0;
}

int roundTrip() {
    constexpr auto name = "SLOTTEST01";
    constexpr auto path = "BAALPHA-SLOTTEST01.aslot";
    unsigned char data[GameSlot::capacity], output[GameSlot::capacity]{};
    for (unsigned i = 0; i < sizeof(data); ++i) data[i] = (i * 29 + 1) & 255;
    if (GameSlot::read(name, output, sizeof(output)) ||
        GameSlot::readIfPresent(name, output, sizeof(output)) != 0u) return 1;
    if (GameSlot::write("../slot", data, 1) || GameSlot::write("123456789012", data, 1) ||
        GameSlot::write(nullptr, data, 1) || GameSlot::write(name, nullptr, 1) ||
        GameSlot::write(name, data, 0) || GameSlot::write(name, data, sizeof(data) + 1)) return 2;
    if (!GameSlot::write(name, data, sizeof(data))) return 3;
    if (GameSlot::read(name, output, sizeof(output) - 1) || output[0]) return 4;
    auto size = GameSlot::read(name, output, sizeof(output));
    if (!size || *size != sizeof(data) || std::memcmp(data, output, *size)) return 5;
    if (!GameSlot::write(name, data, 19)) return 6;
    size = GameSlot::read(name, output, sizeof(output));
    if (!size || *size != 19 || std::memcmp(data, output, *size)) return 7;
    {
        std::fstream file(path, std::ios::in | std::ios::out | std::ios::binary | std::ios::ate);
        if (file.tellg() != 8192) return 8;
        file.seekg(0);
        if (file.get() != 'S' || file.get() != 'C' || file.get() != 0x11 || file.get() != 1) return 9;
        file.seekp(273);
        file.put('\0');
    }
    output[0] = 0;
    if (GameSlot::readIfPresent(name, output, sizeof(output)) || GameSlot::read(name, output, sizeof(output)) || output[0] || GameSlot::write(name, data, 17)) return 10;
    std::ofstream(path, std::ios::binary | std::ios::trunc) << "foreign";
    std::error_code error;
    if (GameSlot::write(name, data, sizeof(data)) || std::filesystem::file_size(path, error) != 7) return 11;
    return 0;
}
}

int main() {
    std::error_code error;
    if (!std::filesystem::create_directory("game-slot-test", error)) return 12;
    std::filesystem::current_path("game-slot-test", error);
    if (error) return 13;
    int result = roundTrip();
    if (!result) result = multiblock();
    std::filesystem::current_path("..", error);
    if (error) return 14;
    std::filesystem::remove_all("game-slot-test", error);
    return result;
}
