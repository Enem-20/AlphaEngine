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

Status GameAudio::trigger(Sound sound, unsigned rate, unsigned volume) {
    const unsigned mask = 1u << voice_;
    SPU_KEY_OFF1 = mask & 0xffff;
    SPU_KEY_OFF2 = mask >> 16;
    SpuSetVoiceStartAddr(voice_, sound.address);
    SpuSetVoicePitch(voice_, getSPUSampleRate(rate));
    SPU_CH_VOL_L(voice_) = volume;
    SPU_CH_VOL_R(voice_) = volume;
    SPU_CH_ADSR1(voice_) = 0x00ff;
    SPU_CH_ADSR2(voice_) = 0;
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
