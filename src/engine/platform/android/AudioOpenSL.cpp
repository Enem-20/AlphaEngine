#include "AudioOutput.hpp"
// OpenSLES_Platform.h defaults to Clang-specific availability attributes.
#if defined(__GNUC__) && !defined(__clang__) && !defined(SL_API_DEPRECATED)
#define SL_API_DEPRECATED(level)
#endif
#include <SLES/OpenSLES_Android.h>
#include <atomic>
#include <memory>
#include <mutex>
#include <new>
#include <sched.h>

namespace Alpha::Engine::Android {
namespace {
// Android allows a single OpenSL engine. Only lifecycle operations take
// this lock, never the mixer, queue callback or per-voice commands.
struct Device {
    std::mutex control;
    SLObjectItf engine{}, mix{};
    SLEngineItf api{};
    bool paused{};

    bool open() noexcept {
        return slCreateEngine(&engine, 0, nullptr, 0, nullptr, nullptr) == SL_RESULT_SUCCESS
            && (*engine)->Realize(engine, SL_BOOLEAN_FALSE) == SL_RESULT_SUCCESS
            && (*engine)->GetInterface(engine, SL_IID_ENGINE, &api) == SL_RESULT_SUCCESS
            && (*api)->CreateOutputMix(api, &mix, 0, nullptr, nullptr) == SL_RESULT_SUCCESS
            && (*mix)->Realize(mix, SL_BOOLEAN_FALSE) == SL_RESULT_SUCCESS;
    }

    void close() noexcept {
        if (mix) (*mix)->Destroy(mix);
        if (engine) (*engine)->Destroy(engine);
        mix = engine = nullptr;
        api = nullptr;
    }
} device;
}

struct AudioOutput::Sink {
    static inline Sink* first{};
    Sink* next{};
    void* context{};
    Render render{};
    SLObjectItf player{};
    SLPlayItf play{};
    SLAndroidSimpleBufferQueueItf queue{};
    static constexpr unsigned capacity = 2, closing = 1u << 31;
    std::int16_t buffers[capacity][frames * channels]{};
    unsigned cursor{};
    std::atomic<unsigned> callbacks{};

    static void refill(SLAndroidSimpleBufferQueueItf queue, void* data) noexcept {
        auto& sink = *static_cast<Sink*>(data);
        if (!(sink.callbacks.fetch_add(1, std::memory_order_acq_rel) & closing)) {
            auto& buffer = sink.buffers[sink.cursor];
            sink.cursor = (sink.cursor + 1) % capacity;
            sink.render(sink.context, buffer, frames);
            (*queue)->Enqueue(queue, buffer, sizeof buffer);
        }
        sink.callbacks.fetch_sub(1, std::memory_order_release);
    }

    bool update() const noexcept {
        const auto state = device.paused ? SL_PLAYSTATE_PAUSED : SL_PLAYSTATE_PLAYING;
        return (*play)->SetPlayState(play, state) == SL_RESULT_SUCCESS;
    }

    bool start() noexcept {
        SLDataLocator_AndroidSimpleBufferQueue input{SL_DATALOCATOR_ANDROIDSIMPLEBUFFERQUEUE, capacity};
        SLDataFormat_PCM pcm{SL_DATAFORMAT_PCM, channels, rate * 1000,
                             SL_PCMSAMPLEFORMAT_FIXED_16, SL_PCMSAMPLEFORMAT_FIXED_16,
                             SL_SPEAKER_FRONT_LEFT | SL_SPEAKER_FRONT_RIGHT, SL_BYTEORDER_LITTLEENDIAN};
        SLDataSource source{&input, &pcm};
        SLDataLocator_OutputMix output{SL_DATALOCATOR_OUTPUTMIX, device.mix};
        SLDataSink target{&output, nullptr};
        const SLInterfaceID id = SL_IID_ANDROIDSIMPLEBUFFERQUEUE;
        const SLboolean required = SL_BOOLEAN_TRUE;
        if ((*device.api)->CreateAudioPlayer(device.api, &player, &source, &target, 1, &id, &required) != SL_RESULT_SUCCESS
            || (*player)->Realize(player, SL_BOOLEAN_FALSE) != SL_RESULT_SUCCESS
            || (*player)->GetInterface(player, SL_IID_PLAY, &play) != SL_RESULT_SUCCESS
            || (*player)->GetInterface(player, id, &queue) != SL_RESULT_SUCCESS
            || (*queue)->RegisterCallback(queue, refill, this) != SL_RESULT_SUCCESS) return false;
        for (auto& buffer : buffers)
            if ((*queue)->Enqueue(queue, buffer, sizeof buffer) != SL_RESULT_SUCCESS) return false;
        return update();
    }

    ~Sink() {
        // Close admission before stopping the player. Only the control thread
        // waits for an in-flight refill, with both PCM and buffers still alive.
        callbacks.fetch_or(closing, std::memory_order_acq_rel);
        while (callbacks.load(std::memory_order_acquire) != closing) sched_yield();
        if (play) (*play)->SetPlayState(play, SL_PLAYSTATE_STOPPED);
        if (queue) {
            (*queue)->RegisterCallback(queue, nullptr, nullptr);
            (*queue)->Clear(queue);
        }
        if (player) (*player)->Destroy(player);
        if (!first) device.close();
    }
};

Status AudioOutput::open(void* context, Render render) {
    std::lock_guard guard(device.control);
    auto sink = std::unique_ptr<Sink>(new (std::nothrow) Sink);
    if (!sink) return fail("Android audio allocation failed");
    sink->context = context;
    sink->render = render;
    if (!Sink::first && !device.open()) return fail("Failed to open OpenSL ES engine");
    if (!sink->start()) return fail("Failed to start OpenSL ES buffer queue");
    sink->next = Sink::first;
    Sink::first = sink_ = sink.release();
    return {};
}

AudioOutput::~AudioOutput() {
    if (!sink_) return;
    std::lock_guard guard(device.control);
    auto** link = &Sink::first;
    while (*link != sink_) link = &(*link)->next;
    *link = sink_->next;
    delete sink_;
}

void audioPaused(bool paused) noexcept {
    std::lock_guard guard(device.control);
    if (paused == device.paused) return;
    device.paused = paused;
    for (auto* sink = AudioOutput::Sink::first; sink; sink = sink->next) sink->update();
}

}
