#pragma once
#include <Alpha/Engine/GameAudio.hpp>
#include <Alpha/Engine/GameSlot.hpp>
#include <Alpha/Engine/GameInput.hpp>
#include <Alpha/Engine/RuntimeResources.hpp>
#include <Alpha/Engine/detail/RuntimeAccess.hpp>
#include <Alpha/Engine/detail/ScriptReflection.hpp>

namespace Alpha::Engine {
namespace MegaDrive {
// VDP tile 0 is a valid blank graphic. Handle 0 means no texture.
class TileMaterial {
    Word attributes_{};
    explicit constexpr TileMaterial(Word attributes) : attributes_(attributes) {}
public:
    static constexpr TileMaterial fromIndex(unsigned tile, unsigned palette) {
        return TileMaterial(tile < 2048 && palette < 4 ? Word(tile | (palette << 13)) : Word{});
    }
    static constexpr TileMaterial textured(TextureHandle image, unsigned palette) {
        return image && image.value() <= 2048 ? fromIndex(unsigned(image.value()) - 1, palette) : TileMaterial(0);
    }
    constexpr TextureHandle texture() const { return TextureHandle{(attributes_ & 0x7ffu) + 1}; }
    constexpr Word attributes() const { return attributes_; }
};
static_assert(sizeof(TileMaterial) == sizeof(Word));
}

struct GamePreferences {
    bool silent{};
    bool swapAB{};
};
struct GameConfig {
    unsigned width{320}, height{224}, frameLimit{};
    bool silent{}, headless{};
    const RomAsset* assets{};
    unsigned assetCount{};
    // Optional 32 KiB caller-owned memory, for a custom mapper or a headless host.
    volatile unsigned char* saveStorage{};
};
struct GraphicsInfo {
    const char* renderer{"VDP"};
    unsigned width{320}, height{224}, refreshRate{60};
};
struct GameCapabilities {
    bool audio{}, saves{}, nativeGeometry{}, lua{};
    unsigned controllers{2};
};
struct Settings {
    const GamePreferences* preferences;
    explicit Settings(const GamePreferences* value) : preferences(value) {}
    const GamePreferences* operator->() const { return preferences; }
};
struct GameWindows {
    const GraphicsInfo* output{};
    const GraphicsInfo* main() const { return output; }
};
struct GameJobs {
    template<class F> Status parallelFor(unsigned count, F&& step) {
        for (unsigned i = 0; i < count; ++i)
            if (auto s = detail::invokeChecked(step, i); !s) return s;
        return {};
    }
    template<class F> auto submit(F&& job) { return job(); }
};

struct Sprite {
    short x{}, y{};
    MegaDrive::Word attributes{};
};
class RenderFrame {
    friend class GameDevice;
    struct Cell { MegaDrive::Byte x, y; MegaDrive::Word attributes; };
    Sprite sprites_[80];
    Cell cells_[96];
    unsigned sprites{}, cells{};
    bool overflow{};
public:
    bool sprite(int x, int y, MegaDrive::TileMaterial material) {
        return sprite(x, y, material.attributes());
    }
    bool cell(unsigned x, unsigned y, MegaDrive::TileMaterial material) {
        return cell(x, y, material.attributes());
    }
    bool sprite(int x, int y, MegaDrive::Word attributes) {
        if (sprites == 80 || x < -128 || x > 383 || y < -128 || y > 895) {
            overflow = true;
            return false;
        }
        sprites_[sprites++] = {short(x), short(y), attributes};
        return true;
    }
    bool cell(unsigned x, unsigned y, MegaDrive::Word attributes) {
        if (cells == 96 || x >= MegaDrive::columns || y >= MegaDrive::rows) {
            overflow = true;
            return false;
        }
        cells_[cells++] = {MegaDrive::Byte(x), MegaDrive::Byte(y), attributes};
        return true;
    }
    bool valid() const { return !overflow; }
    unsigned commandCount() const { return sprites + cells; }
    void reset() { sprites = cells = 0; overflow = false; }
};

class GameDevice {
    detail::SharedOwner messages_;
    GameJobs jobs_;
    MegaDrive::GameAudio audio_;
    GamePreferences preferences_;
    GraphicsInfo info_;
    GameInput pads_[2]{};
    unsigned remaining_{};
    bool headless_{true}, quit_{}, presenting_{};
public:
    detail::RuntimeAccess access;
    detail::SceneResources catalog;
    [[nodiscard]] Status open(const GameConfig& config);
    void close();
    [[nodiscard]] Status present(const RenderFrame& scene, const RenderFrame& overlay,
                                 const RenderFrame* extra);
    GameInput input(unsigned i = 0) const { return i < 2 ? pads_[i] : GameInput{}; }
    GameJobs& jobs() { return jobs_; }
    Shared shared() const noexcept;
    Settings settings() const { return Settings(&preferences_); }
    Result<GamePreferences> currentSettings() const { return preferences_; }
    Status applySettings(GamePreferences preferences);
    Status saveSettings() const;
    Status reloadSettings();
    GameWindows windows() const { return {headless_ ? nullptr : &info_}; }
    Result<GraphicsInfo> graphicsInfo() const { return info_; }
    Result<GameCapabilities> capabilities() const {
        return GameCapabilities{!preferences_.silent && !headless_, GameSlot::available()};
    }
    auto& audio() { return audio_; }
    bool shouldQuit() const { return quit_ || access.stopped(); }
    void requestQuit() { quit_ = true; }
};
}
