#include <Alpha/Engine/GameDevice.hpp>
#include <Alpha/Engine/FixedArchive.hpp>

extern "C" volatile unsigned char __alpha_sram[] __attribute__((weak));

namespace Alpha::Engine {
namespace {
constexpr unsigned prefsSchema = fixedSchema<GamePreferences>();
constexpr auto prefsName = ":prefs";

GameInput sample(unsigned player, unsigned previous, bool swapAB) {
    const auto buttons = MegaDrive::buttons(player);
    unsigned short held = 0;
    const auto map = [&](MegaDrive::Button mask, GameButton button) {
        if (buttons & mask) held |= static_cast<unsigned short>(button);
    };
    map(MegaDrive::Up, GameButton::Up);
    map(MegaDrive::Down, GameButton::Down);
    map(MegaDrive::Left, GameButton::Left);
    map(MegaDrive::Right, GameButton::Right);
    map(MegaDrive::Start, GameButton::Start);
    map(MegaDrive::A, swapAB ? GameButton::Cross : GameButton::Square);
    map(MegaDrive::B, swapAB ? GameButton::Square : GameButton::Cross);
    map(MegaDrive::C, GameButton::Circle);
    return {held, static_cast<unsigned short>(held & ~previous)};
}
}

Status GameDevice::open(const GameConfig& config) {
    if (!messages_.service) return fail("Cartridge already active");
    if (config.width != 320 || config.height != 224 || (config.assetCount && !config.assets))
        return fail("Invalid cartridge settings");
    catalog = {config.assets, config.assetCount};
    remaining_ = config.frameLimit;
    preferences_.silent = config.silent;
    headless_ = config.headless;
    if (!headless_) {
        MegaDrive::initialize();
        info_.refreshRate = MegaDrive::pal() ? 50 : 60;
    }
    if (!audio_.open(headless_ || config.silent)) return fail("Audio hardware busy");
    if (config.saveStorage) GameSlot::mount(config.saveStorage);
    else GameSlot::mount(headless_ ? nullptr : __alpha_sram, 2);
    return {};
}

void GameDevice::close() {
    audio_.close();
    GameSlot::mount(nullptr);
    if (presenting_) MegaDrive::display(false);
}
Status GameDevice::applySettings(GamePreferences prefs) {
    if (auto s = access.requireIdle(); !s) return s;
    if (!headless_ && prefs.silent != preferences_.silent) {
        audio_.close();
        if (!audio_.open(prefs.silent)) {
            (void)audio_.open(preferences_.silent);
            return fail("Audio hardware busy");
        }
    }
    preferences_ = prefs;
    return {};
}
Status GameDevice::saveSettings() const {
    if (auto s = access.requireIdle(); !s) return s;
    return GameSlot::encode(prefsName, [&](void* data, unsigned bytes) -> Result<unsigned> {
        FixedWriter out(data, bytes, prefsSchema);
        if (auto s = out.write(preferences_); !s) return fail(s.error());
        return out.finish();
    });
}
Status GameDevice::reloadSettings() {
    if (auto s = access.requireIdle(); !s) return s;
    return GameSlot::decode(prefsName, [&](const void* data, unsigned bytes) -> Status {
        GamePreferences prefs;
        FixedReader in(data, bytes, prefsSchema);
        if (!in.read(prefs) || !in.finish()) return fail("Bad preferences");
        return applySettings(prefs);
    });
}
Status GameDevice::present(const RenderFrame& scene, const RenderFrame& overlay, const RenderFrame* extra) {
    const RenderFrame* layers[]{&scene, &overlay, extra};
    unsigned count{}, cells{};
    for (auto* layer : layers) {
        if (!layer) continue;
        count += layer->sprites;
        cells += layer->cells;
        if (!layer->valid() || count > 80 || cells > 96) return fail("VDP frame overflow");
    }
    if (!headless_) {
        if (presenting_) MegaDrive::vblank();
        unsigned slot = 0;
        if (!count) MegaDrive::sprite(0, -64, -64, 0, true);
        for (auto* layer : layers) {
            if (!layer) continue;
            for (unsigned i = 0; i < layer->sprites; ++i) {
                const auto& s = layer->sprites_[i];
                MegaDrive::sprite(slot, s.x, s.y, s.attributes, slot + 1 == count);
                ++slot;
            }
            for (unsigned i = 0; i < layer->cells; ++i) {
                const auto& c = layer->cells_[i];
                MegaDrive::cell(c.x, c.y, c.attributes);
            }
        }
        if (!presenting_) {
            MegaDrive::display(true);
            presenting_ = true;
        }
        for (unsigned i = 0; i < 2; ++i) pads_[i] = sample(i, pads_[i].buttons, preferences_.swapAB);
    }
    if (remaining_ && !--remaining_) quit_ = true;
    return {};
}
}
