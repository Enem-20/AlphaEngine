#include "Sky.hpp"
#include <android/input.h>
#include <android/log.h>
#include <android/looper.h>
#include <android/native_activity.h>
#include <android/native_window.h>
#include <sys/timerfd.h>
#include <unistd.h>
#include <new>

namespace {
using namespace StarRun;

// Android dispatches activity callbacks, input and the frame timer on one looper.
struct Activity {
    ANativeActivity* owner;
    ALooper* loop{ALooper_forThread()};
    int timer{timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC)};
    ANativeWindow* window{};
    AInputQueue* input{};
    int screenWidth{}, screenHeight{};
    bool resumed{};
    Flight flight;

    explicit Activity(ANativeActivity* activity) : owner(activity) {}
    ~Activity() {
        if (input) AInputQueue_detachLooper(input);
        if (timer >= 0) {
            if (loop) ALooper_removeFd(loop, timer);
            close(timer);
        }
    }
    void stop(const char* reason) {
        __android_log_print(ANDROID_LOG_ERROR, "StarRun", "%s", reason);
        ANativeActivity_finish(owner);
    }
    void schedule() {
        itimerspec rate{};
        if (resumed && window) {
            rate.it_interval.tv_nsec = 1'000'000'000 / 60;
            rate.it_value = rate.it_interval;
        }
        if (timerfd_settime(timer, 0, &rate, nullptr)) stop("Frame timer failed");
    }
    void draw() {
        ANativeWindow_Buffer buffer{};
        if (!window || ANativeWindow_lock(window, &buffer, nullptr)) return;
        if (buffer.format == WINDOW_FORMAT_RGBA_8888 && buffer.width == width && buffer.height == height)
            Sky{static_cast<Color*>(buffer.bits), buffer.stride}.draw(flight);
        ANativeWindow_unlockAndPost(window);
    }
    void attach(ANativeWindow* surface) {
        const int w = ANativeWindow_getWidth(surface), h = ANativeWindow_getHeight(surface);
        if (w <= 0 || h <= 0) {
            window = nullptr;
            schedule();
            return;
        }
        // Touch coordinates use the view size, before the buffer is scaled.
        if (surface == window && w == width && h == height) return;
        screenWidth = w;
        screenHeight = h;
        if (ANativeWindow_setBuffersGeometry(surface, width, height, WINDOW_FORMAT_RGBA_8888))
            return stop("Unable to configure the display");
        window = surface;
        draw();
        schedule();
    }
    static int frame(int fd, int, void* context) {
        auto& self = *static_cast<Activity*>(context);
        std::uint64_t ticks{};
        if (read(fd, &ticks, sizeof ticks) != sizeof ticks || !self.resumed || !self.window) return 1;
        for (auto i = std::min<std::uint64_t>(ticks, 4); i; --i) {
            if (auto result = self.flight.tick(); !result) {
                self.stop(result.error().c_str());
                return 0;
            }
        }
        self.draw();
        return 1;
    }
    static int touch(int, int, void* context) {
        auto& self = *static_cast<Activity*>(context);
        AInputEvent* event{};
        while (self.input && AInputQueue_getEvent(self.input, &event) >= 0) {
            if (AInputQueue_preDispatchEvent(self.input, event)) continue;
            const bool motion = AInputEvent_getType(event) == AINPUT_EVENT_TYPE_MOTION;
            if (motion && self.window && AMotionEvent_getPointerCount(event)) {
                const auto action = AMotionEvent_getAction(event) & AMOTION_EVENT_ACTION_MASK;
                if (action == AMOTION_EVENT_ACTION_DOWN || action == AMOTION_EVENT_ACTION_MOVE)
                    self.flight.touch(AMotionEvent_getX(event, 0), AMotionEvent_getY(event, 0),
                                      self.screenWidth, self.screenHeight);
            }
            AInputQueue_finishEvent(self.input, event, motion);
        }
        return 1;
    }
};
Activity& state(ANativeActivity* app) { return *static_cast<Activity*>(app->instance); }
}

extern "C" __attribute__((visibility("default")))
void ANativeActivity_onCreate(ANativeActivity* app, void*, std::size_t) {
    auto* activity = new (std::nothrow) Activity(app);
    if (!activity) return ANativeActivity_finish(app);
    app->instance = activity;
    auto& cb = *app->callbacks;
    cb.onDestroy = [](ANativeActivity* a) { delete &state(a); a->instance = nullptr; };
    if (auto result = activity->flight.start(); !result) return activity->stop(result.error().c_str());
    if (!activity->loop || activity->timer < 0 ||
        ALooper_addFd(activity->loop, activity->timer, ALOOPER_POLL_CALLBACK,
                      ALOOPER_EVENT_INPUT, Activity::frame, activity) < 0)
        return activity->stop("Unable to register frame timer");
    cb.onResume = [](ANativeActivity* a) { state(a).resumed = true; state(a).schedule(); };
    cb.onPause = [](ANativeActivity* a) { state(a).resumed = false; state(a).schedule(); };
    cb.onNativeWindowCreated = [](ANativeActivity* a, ANativeWindow* window) { state(a).attach(window); };
    cb.onNativeWindowResized = cb.onNativeWindowCreated;
    cb.onNativeWindowRedrawNeeded = [](ANativeActivity* a, ANativeWindow*) { state(a).draw(); };
    cb.onNativeWindowDestroyed = [](ANativeActivity* a, ANativeWindow*) {
        state(a).window = nullptr;
        state(a).schedule();
    };
    cb.onInputQueueCreated = [](ANativeActivity* a, AInputQueue* queue) {
        auto& self = state(a);
        self.input = queue;
        AInputQueue_attachLooper(queue, self.loop, ALOOPER_POLL_CALLBACK, Activity::touch, &self);
    };
    cb.onInputQueueDestroyed = [](ANativeActivity* a, AInputQueue* queue) {
        AInputQueue_detachLooper(queue);
        state(a).input = nullptr;
    };
}
