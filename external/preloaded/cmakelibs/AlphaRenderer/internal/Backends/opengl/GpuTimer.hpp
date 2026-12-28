#pragma once

#include "GLApi.hpp"
#include <Alpha/Contracts/GpuProfile.hpp>

namespace Alpha::Engine::Render::GL {

class GpuTimer {
    static constexpr unsigned capacity = 4;
    GLuint ids_[capacity]{};
    std::uint32_t sessions_[capacity]{};
    unsigned first_{}, count_{};
    bool initialized_{};
    PFNGLDELETEQUERIESPROC destroy_{};
    PFNGLBEGINQUERYPROC begin_{};
    PFNGLENDQUERYPROC end_{};
    PFNGLGETQUERYOBJECTUIVPROC available_{};
    PFNGLGETQUERYOBJECTUI64VPROC result_{};

    void init(const Profile& profile) {
        initialized_ = true;
        const bool core = profile.backend == GraphicsBackend::OpenGL33 || SDL_GL_ExtensionSupported("GL_ARB_timer_query");
        if (!core && !SDL_GL_ExtensionSupported("GL_EXT_timer_query")) return;
        PFNGLGENQUERIESPROC create{};
        PFNGLGETQUERYIVPROC bits{};
        if (!load(create, "glGenQueries") || !load(destroy_, "glDeleteQueries") ||
            !load(begin_, "glBeginQuery") || !load(end_, "glEndQuery") ||
            !load(bits, "glGetQueryiv") || !load(available_, "glGetQueryObjectuiv") ||
            !load(result_, core ? "glGetQueryObjectui64v" : "glGetQueryObjectui64vEXT")) return;
        GLint width{};
        bits(GL_TIME_ELAPSED, GL_QUERY_COUNTER_BITS, &width);
        if (width) create(capacity, ids_);
    }

public:
    GpuTimer() = default;
    GpuTimer(const GpuTimer&) = delete;
    void release() {
        if (ids_[0]) destroy_(capacity, ids_);
    }
    bool begin(const Profile& profile, GpuProfile::Request request) {
        if (!initialized_) init(profile);
        if (!ids_[0]) {
            request.publish(GpuProfile::unavailable);
            return false;
        }
        if (count_) {
            GLuint ready{};
            available_(ids_[first_], GL_QUERY_RESULT_AVAILABLE, &ready);
            if (ready) {
                if (sessions_[first_] == request.session) {
                    GLuint64 ns{};
                    result_(ids_[first_], GL_QUERY_RESULT, &ns);
                    request.publish(ns);
                }
                first_ = (first_ + 1) % capacity;
                --count_;
            }
        }
        if (count_ == capacity) return false;
        const unsigned slot = (first_ + count_++) % capacity;
        sessions_[slot] = request.session;
        begin_(GL_TIME_ELAPSED, ids_[slot]);
        return true;
    }
    void end() { end_(GL_TIME_ELAPSED); }
};

}
