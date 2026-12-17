#include <Alpha/Engine/Module.hpp>
#include <ResourceMemory.hpp>
#include <array>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <vector>

using namespace Alpha::Engine;

namespace {
struct Palette {
    static constexpr auto assetType = "Palette";
    std::string_view name;
    double opacity = 0.5;
    int edition = PALETTE_VERSION;
    bool hdr = true;
    std::array<int, 3> rgb{240, 192, 24};
    std::vector<std::string> names{"red", "green", "blue"};
    const int* raw = rgb.data();
    std::span<const int> samples{rgb};

    int channel(int index) const noexcept {
        return index >= 1 && index <= 3 ? rgb[index - 1] / PALETTE_VERSION : 0;
    }
    int channel(std::string_view key) const noexcept {
        for (int i = 0; i < 3; ++i)
            if (names[i] == key) return channel(i + 1);
        return 0;
    }
    Result<int> checked(int index) const {
        if (index < 1 || index > 3) return fail("Invalid channel");
        return channel(index);
    }
    std::string tag(std::string_view suffix) const { return std::string(name).append(suffix); }
    const int* channels() const noexcept { return raw; }
    void reset() noexcept { rgb.fill(0); }

private:
    int secret = 42;
    int hidden() const noexcept { return secret; }
};

struct Storage {
    ResourceBlock text;
    Palette asset;
};

Result<std::unique_ptr<Storage>> decode(std::span<const std::byte> bytes, AssetDecodeContext& context) {
    if (bytes.empty()) return fail("Missing palette name");
    auto text = context.memory->allocate(bytes.size());
    if (!text) return context.transient(std::move(text).error());
    std::memcpy(text->data(), bytes.data(), bytes.size());
    auto palette = std::make_unique<Storage>();
    palette->asset.name = {reinterpret_cast<const char*>(text->data()), text->size()};
    palette->text = std::move(*text);
    return palette;
}

constexpr AssetModule assets{assetDecoder<decode>(".palette")};
}
