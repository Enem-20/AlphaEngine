#pragma once

#include "GLApi.hpp"
#include "../GpuTimeline.hpp"
#include <memory>

namespace Alpha::Engine::Render::GL {

class GpuTimer {
    static constexpr unsigned capacity = 4;
    struct Slot {
        GpuTimeline timeline;
        std::uint32_t session{};
        GLuint ids[GpuTimeline::queries]{};
    };
    std::unique_ptr<Slot[]> slots_;
    Slot* active_{};
    unsigned first_{}, count_{};
    GLint width_{};
    bool initialized_{};
    PFNGLDELETEQUERIESPROC destroy_{};
    PFNGLQUERYCOUNTERPROC stamp_{};
    PFNGLBEGINQUERYPROC begin_{};
    PFNGLENDQUERYPROC end_{};
    PFNGLGETQUERYOBJECTUIVPROC available_{};
    PFNGLGETQUERYOBJECTUI64VPROC result_{};

    unsigned queries() const { return stamp_ ? GpuTimeline::queries : 1; }

    void init(const Profile& profile) {
        initialized_ = true;
        const bool core = profile.backend == GraphicsBackend::OpenGL33 || SDL_GL_ExtensionSupported("GL_ARB_timer_query");
        if (!core && !SDL_GL_ExtensionSupported("GL_EXT_timer_query")) return;
        PFNGLGENQUERIESPROC create{};
        PFNGLGETQUERYIVPROC bits{};
        if (!load(create, "glGenQueries") || !load(destroy_, "glDeleteQueries") ||
            !load(bits, "glGetQueryiv") || !load(available_, "glGetQueryObjectuiv") ||
            !load(result_, core ? "glGetQueryObjectui64v" : "glGetQueryObjectui64vEXT")) return;
        if (core && load(stamp_, "glQueryCounter")) bits(GL_TIMESTAMP, GL_QUERY_COUNTER_BITS, &width_);
        if (!width_) {
            // Older contexts can still provide total elapsed GPU time.
            stamp_ = nullptr;
            if (!load(begin_, "glBeginQuery") || !load(end_, "glEndQuery")) return;
            bits(GL_TIME_ELAPSED, GL_QUERY_COUNTER_BITS, &width_);
            if (!width_) return;
        }
        slots_ = std::make_unique<Slot[]>(capacity);
        for (unsigned i = 0; i < capacity; ++i) create(queries(), slots_[i].ids);
    }

    void poll(GpuProfile::Request request) {
        auto& slot = slots_[first_];
        const auto last = stamp_ ? slot.timeline.end() : 0;
        GLuint ready{};
        available_(slot.ids[last], GL_QUERY_RESULT_AVAILABLE, &ready);
        if (!ready) return;
        if (slot.session == request.session) {
            // Availability of the last timestamp covers earlier queries of the same type.
            std::uint64_t times[GpuTimeline::queries];
            for (unsigned i = 0; i <= last; ++i) {
                GLuint64 value{};
                result_(slot.ids[i], GL_QUERY_RESULT, &value);
                times[i] = value;
            }
            if (stamp_) request.publish(slot.timeline.sample(times, width_, 1));
            else request.publish(times[0]);
        }
        first_ = (first_ + 1) % capacity;
        --count_;
    }

public:
    GpuTimer() = default;
    GpuTimer(const GpuTimer&) = delete;
    void release() {
        if (slots_) for (unsigned i = 0; i < capacity; ++i) destroy_(queries(), slots_[i].ids);
        slots_.reset();
    }
    bool begin(const Profile& profile, GpuProfile::Request request) {
        if (!initialized_) init(profile);
        if (!slots_) {
            request.publish(GpuProfile::unavailable);
            return false;
        }
        if (count_) poll(request);
        if (count_ == capacity) return false;
        auto& slot = slots_[(first_ + count_++) % capacity];
        slot.session = request.session;
        if (stamp_) {
            slot.timeline.reset();
            active_ = &slot;
            stamp_(slot.ids[0], GL_TIMESTAMP);
        } else begin_(GL_TIME_ELAPSED, slot.ids[0]);
        return true;
    }
    bool active() const noexcept { return active_ != nullptr; }
    void pass(GpuPass pass) {
        if (!active_) return;
        if (auto index = active_->timeline.mark(pass)) stamp_(active_->ids[index], GL_TIMESTAMP);
    }
    void end() {
        if (active_) {
            stamp_(active_->ids[active_->timeline.end()], GL_TIMESTAMP);
            active_ = nullptr;
        } else end_(GL_TIME_ELAPSED);
    }
};

}
