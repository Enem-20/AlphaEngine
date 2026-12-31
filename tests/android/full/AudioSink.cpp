#include "AudioCheck.hpp"

namespace Alpha::Engine::Android {
namespace {
AudioOutput* owner{};
void* current{};
AudioOutput::Render callback{};
bool paused{};
}

Status AudioOutput::open(void* context, Render render) {
    if (owner) return fail("Offline audio sink already active");
    owner = this;
    current = context;
    callback = render;
    return {};
}

AudioOutput::~AudioOutput() {
    if (owner != this) return;
    owner = nullptr;
    callback = nullptr;
    current = nullptr;
}

void audioPaused(bool value) noexcept { paused = value; }

bool pullAudio(std::int16_t* output, unsigned frames) noexcept {
    if (!callback || paused) return false;
    callback(current, output, frames);
    return true;
}
}
