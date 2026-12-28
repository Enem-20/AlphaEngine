#include <Alpha/Engine/GameAudio.hpp>
#include <psxspu.h>

namespace Alpha::Engine {
namespace {
GameAudio* owner{};
}

Status GameAudio::activate() {
    if (owner) return fail("SPU is already in use");
    SpuInit();
    owner = this;
    return {};
}

Status GameAudio::transfer(const void* adpcm, unsigned bytes, unsigned) {
    SpuSetTransferMode(SPU_TRANSFER_BY_DMA);
    SpuSetTransferStartAddr(next_);
    if (SpuWrite(static_cast<const std::uint32_t*>(adpcm), bytes) != bytes)
        return fail("SPU transfer failed");
    SpuIsTransferCompleted(SPU_TRANSFER_WAIT);
    return {};
}

void GameAudio::release(unsigned slot) {
    const unsigned mask = 1u << slot;
    SPU_KEY_OFF1 = mask & 0xffff;
    SPU_KEY_OFF2 = mask >> 16;
}
void GameAudio::levels(unsigned slot, unsigned left, unsigned right) {
    SPU_CH_VOL_L(slot) = left;
    SPU_CH_VOL_R(slot) = right;
}
Status GameAudio::trigger(unsigned slot, Sound sound, unsigned rate, unsigned left, unsigned right) {
    const unsigned mask = 1u << slot;
    release(slot);
    SpuSetVoiceStartAddr(slot, sound.address);
    SpuSetVoicePitch(slot, getSPUSampleRate(rate));
    levels(slot, left, right);
    SPU_CH_ADSR1(slot) = 0x00ff;
    SPU_CH_ADSR2(slot) = 0;
    SPU_KEY_ON1 = mask & 0xffff;
    SPU_KEY_ON2 = mask >> 16;
    return {};
}

void GameAudio::deactivate() {
    SPU_KEY_OFF1 = 0xffff;
    SPU_KEY_OFF2 = 0xff;
    owner = nullptr;
}
}
