#pragma once

#include "../RenderTypes.hpp"
#include "GLApi.hpp"

namespace Alpha::Engine::Render::GL {

struct Framebuffers {
    PFNGLGENFRAMEBUFFERSPROC generate{};
    PFNGLDELETEFRAMEBUFFERSPROC destroy{};
    PFNGLBINDFRAMEBUFFERPROC bind{};
    PFNGLFRAMEBUFFERTEXTURE2DPROC attach{};
    PFNGLCHECKFRAMEBUFFERSTATUSPROC check{};
    PFNGLBLITFRAMEBUFFERPROC blit{};
    PFNGLCOPYTEXSUBIMAGE2DPROC copy{};
    PFNGLGENRENDERBUFFERSPROC generateStorage{};
    PFNGLDELETERENDERBUFFERSPROC deleteStorage{};
    PFNGLBINDRENDERBUFFERPROC bindStorage{};
    PFNGLRENDERBUFFERSTORAGEPROC storage{};
    PFNGLRENDERBUFFERSTORAGEMULTISAMPLEPROC multisample{};
    PFNGLFRAMEBUFFERRENDERBUFFERPROC attachStorage{};
    GLint maxSamples{}, maxSize{};
    GLuint screen{};
    bool red{}, floating{}, ready{};

    Status init(const Profile& profile) {
        if (ready) return {};
        const bool core = profile.major >= 3 || SDL_GL_ExtensionSupported("GL_ARB_framebuffer_object");
        if (core || SDL_GL_ExtensionSupported("GL_EXT_framebuffer_object")) {
            auto entry = [core](auto& proc, const char* name) {
                return load(proc, core ? name : (std::string(name) + "EXT").c_str());
            };
            if (auto s = entry(generate, "glGenFramebuffers"); !s) return s;
            if (auto s = entry(destroy, "glDeleteFramebuffers"); !s) return s;
            if (auto s = entry(bind, "glBindFramebuffer"); !s) return s;
            if (auto s = entry(attach, "glFramebufferTexture2D"); !s) return s;
            if (auto s = entry(check, "glCheckFramebufferStatus"); !s) return s;
            if (auto s = entry(generateStorage, "glGenRenderbuffers"); !s) return s;
            if (auto s = entry(deleteStorage, "glDeleteRenderbuffers"); !s) return s;
            if (auto s = entry(bindStorage, "glBindRenderbuffer"); !s) return s;
            if (auto s = entry(storage, "glRenderbufferStorage"); !s) return s;
            if (auto s = entry(attachStorage, "glFramebufferRenderbuffer"); !s) return s;
            if (auto s = call<PFNGLGETINTEGERVPROC>("glGetIntegerv", GL_MAX_RENDERBUFFER_SIZE, &maxSize); !s)
                return s;
            if (core || SDL_GL_ExtensionSupported("GL_EXT_framebuffer_blit")) {
                if (auto s = entry(blit, "glBlitFramebuffer"); !s) return s;
                if (core || SDL_GL_ExtensionSupported("GL_EXT_framebuffer_multisample")) {
                    if (auto s = entry(multisample, "glRenderbufferStorageMultisample"); !s) return s;
                    if (auto s = call<PFNGLGETINTEGERVPROC>("glGetIntegerv", GL_MAX_SAMPLES, &maxSamples); !s)
                        return s;
                }
            }
            red = profile.major >= 3 || SDL_GL_ExtensionSupported("GL_ARB_texture_rg");
            floating = profile.major >= 3 || SDL_GL_ExtensionSupported("GL_ARB_texture_float");
        }
        if (!blit) {
            if (auto s = load(copy, "glCopyTexSubImage2D"); !s) return s;
        }
        ready = true;
        return {};
    }
};

struct FrameTarget {
    struct Spec {
        GLsizei w{}, h{};
        bool depth{}, scene{}, hdr{};
        bool operator==(const Spec&) const = default;
    };
    Spec spec;
    GLuint texture{}, output{}, samples{}, color{}, z{};
    std::uint64_t bytes{};

    void retire(auto& pending) const {
        if (color) pending.renderbuffer(color);
        if (z) pending.renderbuffer(z);
        if (texture) pending.deleteTextures(1, &texture);
    }

    void resolve(const Framebuffers& fb) const {
        fb.bind(GL_DRAW_FRAMEBUFFER, output);
        fb.blit(0, 0, spec.w, spec.h, 0, 0, spec.w, spec.h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }

    void drop(const auto& gl) {
        const auto& fb = gl.framebuffers;
        if (samples) fb.destroy(1, &samples);
        if (output) fb.destroy(1, &output);
        if (color) fb.deleteStorage(1, &color);
        if (z) fb.deleteStorage(1, &z);
        if (texture) gl.deleteTextures(1, &texture);
        *this = {};
    }

    static Status allocate(FrameTarget& slot, const auto& gl, GLenum format, bool msaa) {
        const auto& fb = gl.framebuffers;
        const auto& [w, h, depth, scene, hdr] = slot.spec;
        const std::uint64_t pixels = std::uint64_t(w) * h;
        slot.bytes = pixels * (format == GL_R16 ? 2 : format == GL_RGBA16F ? 8 : 4);
        gl.genTextures(1, &slot.texture);
        gl.bindTexture(GL_TEXTURE_2D, slot.texture);
        gl.texImage2D(GL_TEXTURE_2D, 0, format, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        gl.texParameter(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        gl.texParameter(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        gl.texParameter(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        gl.texParameter(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        gl.bindTexture(GL_TEXTURE_2D, 0);
        if (!fb.bind) return gl.checkGL();
        fb.generate(1, &slot.output);
        fb.bind(GL_FRAMEBUFFER, slot.output);
        fb.attach(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, slot.texture, 0);
        auto buffer = [&](GLuint& id, GLenum attachment, GLenum internal) {
            const unsigned pixelBytes = internal == GL_DEPTH_COMPONENT16 || internal == GL_R16 ? 2 : internal == GL_RGBA16F ? 8 : 4;
            slot.bytes += pixels * pixelBytes * (msaa ? gl.msaaSamples : 1u);
            fb.generateStorage(1, &id);
            fb.bindStorage(GL_RENDERBUFFER, id);
            if (msaa) fb.multisample(GL_RENDERBUFFER, gl.msaaSamples, internal, w, h);
            else fb.storage(GL_RENDERBUFFER, internal, w, h);
            fb.attachStorage(GL_FRAMEBUFFER, attachment, GL_RENDERBUFFER, id);
        };
        bool complete = fb.check(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        if (scene && complete) {
            if (msaa) {
                fb.generate(1, &slot.samples);
                fb.bind(GL_FRAMEBUFFER, slot.samples);
                buffer(slot.color, GL_COLOR_ATTACHMENT0, format);
            }
            if (gl.limits.stencil) {
                buffer(slot.z, GL_DEPTH_ATTACHMENT, GL_DEPTH24_STENCIL8);
                fb.attachStorage(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, slot.z);
            } else buffer(slot.z, GL_DEPTH_ATTACHMENT, gl.depthBits == 24 ? GL_DEPTH_COMPONENT24 : GL_DEPTH_COMPONENT16);
            fb.bindStorage(GL_RENDERBUFFER, 0);
            complete = fb.check(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        }
        fb.bind(GL_FRAMEBUFFER, fb.screen);
        if (auto s = gl.checkGL(); !s) return s;
        if (!complete) return fail("Incomplete OpenGL graph framebuffer");
        return {};
    }

    Status configure(const auto& gl, Spec requested) {
        if (spec == requested) return {};
        const auto& fb = gl.framebuffers;
        const bool msaa = requested.scene && gl.msaaSamples > 1 &&
            gl.msaaSamples <= static_cast<unsigned>(fb.maxSamples);
        for (const auto format : {GL_RGBA16F, GL_R32F, GL_R16, GL_RGBA8}) {
            if (format == GL_RGBA16F) {
                if (!requested.hdr || requested.depth || !fb.floating) continue;
            } else if (format != GL_RGBA8 && (!requested.depth || !fb.red || (format == GL_R32F && !fb.floating)))
                continue;
            for (bool multi = msaa;; multi = false) {
                drop(gl);
                spec = requested;
                auto status = allocate(*this, gl, format, multi);
                if (status) return {};
                if (!multi) {
                    if (format != GL_RGBA8) break;
                    drop(gl);
                    return status;
                }
            }
        }
        return fail("No compatible OpenGL graph format");
    }
};

class GraphTargets {
    using Spec = FrameTarget::Spec;
    struct Request {
        Spec spec;
        std::uint32_t producer = UINT32_MAX;
    };
    std::vector<Request> requests_;
    std::vector<FrameTarget> slots_;
    std::vector<GLuint> shaders_;
    bool sizeWarned_{};

public:
    std::uint64_t bytes() const noexcept {
        std::uint64_t result{};
        for (const auto& slot : slots_) result += slot.bytes;
        return result;
    }

    void retire(auto& pending) {
        for (const auto& slot : slots_) slot.retire(pending);
        slots_.clear();
    }

    void release(const auto& gl) {
        for (auto& slot : slots_) slot.drop(gl);
        slots_.clear();
    }

    Status prepare(auto& gl, const Host& host, const RenderGraph& graph, int width, int height) {
        if (graph.nodes.empty() || graph.slots >= graph.nodes.size())
            return fail("Invalid OpenGL graph size");
        if (auto s = gl.framebuffers.init(gl.profile); !s) return s;
        shaders_.resize(graph.nodes.size());
        requests_.assign(graph.slots, {});
        for (std::size_t i = 0; i < graph.nodes.size(); ++i) {
            const auto& node = graph.nodes[i];
            const bool screen = i + 1 == graph.nodes.size();
            const bool scene = node.kind != GraphKind::Fullscreen;
            if (screen ? (scene || node.slot != UINT32_MAX) : node.slot >= graph.slots)
                return fail("Invalid OpenGL graph target: " + node.name);
            for (auto source : node.inputs) {
                if (source >= i || node.slot == graph.nodes[source].slot ||
                    requests_[graph.nodes[source].slot].producer != source)
                    return fail("Invalid OpenGL graph dependency: " + node.name);
            }
            if (scene) {
                if (!node.selectiveTextures && node.inputs.size() > 1) return fail("Expected at most one scene input: " + node.name);
            } else {
                shaders_[i] = gl.program;
                if (node.inputs.empty()) return fail("Missing fullscreen input: " + node.name);
                if (const auto& shader = node.program) {
                    if (shader->wordCount || shader->samplerCount != node.inputs.size() - 1 ||
                        shader->samplerCount > gl.limits.samplers)
                        return fail("Invalid OpenGL graph shader bindings: " + node.name);
                    auto linked = gl.programs.resolve(host, gl.profile, *shader);
                    if (!linked) return std::unexpected(std::move(linked).error());
                    shaders_[i] = (*linked)->id;
                }
            }
            if (screen) continue;
            auto [w, h] = node.extent.size(width, height);
            const auto& fb = gl.framebuffers;
            if (!fb.bind && w && h) {
                const auto fit = std::min(double(std::min(width, gl.maxTextureSize)) / w,
                                          double(std::min(height, gl.maxTextureSize)) / h);
                if (fit < 1.) {
                    w = static_cast<std::uint32_t>(std::max(1., std::round(w * fit)));
                    h = static_cast<std::uint32_t>(std::max(1., std::round(h * fit)));
                    if (!sizeWarned_ && host.log) {
                        const auto message = "OpenGL without framebuffer objects: fitting graph targets to the window, " +
                            node.name + " reduced to " + std::to_string(w) + "x" + std::to_string(h);
                        host.log(host.context, message.c_str());
                        sizeWarned_ = true;
                    }
                }
            }
            const auto limit = static_cast<unsigned>(scene && fb.bind
                ? std::min(gl.maxTextureSize, fb.maxSize) : gl.maxTextureSize);
            if (!w || !h || w > limit || h > limit)
                return fail("OpenGL graph target exceeds device limits: " + node.name);
            auto& request = requests_[node.slot];
            const Spec spec{static_cast<int>(w), static_cast<int>(h), node.kind == GraphKind::Depth,
                            scene || request.spec.scene, graph.hdr};
            if (request.producer != UINT32_MAX && (request.spec.w != spec.w || request.spec.h != spec.h ||
                                                   request.spec.depth != spec.depth))
                return fail("Incompatible OpenGL graph slot: " + node.name);
            request = {spec, static_cast<std::uint32_t>(i)};
        }
        for (std::size_t i = graph.slots; i < slots_.size(); ++i) slots_[i].drop(gl);
        slots_.resize(graph.slots);
        for (std::size_t i = 0; i < slots_.size(); ++i) {
            if (auto s = slots_[i].configure(gl, requests_[i].spec); !s) return s;
        }
        return {};
    }

    GLuint shader(std::size_t index) const { return shaders_[index]; }
    GLuint input(const RenderGraph& graph, std::uint32_t index) const {
        return slots_[graph.nodes[index].slot].texture;
    }

    void begin(const auto& gl, const GraphNode& node, int width, int height) const {
        GLuint target = gl.framebuffers.screen;
        if (node.slot != UINT32_MAX) {
            const auto& slot = slots_[node.slot];
            target = slot.samples && node.kind != GraphKind::Fullscreen ? slot.samples : slot.output;
            width = slot.spec.w;
            height = slot.spec.h;
        }
        if (auto bind = gl.framebuffers.bind) bind(GL_FRAMEBUFFER, target);
        gl.viewport(0, 0, width, height);
    }

    void resolve(const auto& gl, const GraphNode& node) const {
        if (node.slot == UINT32_MAX) return;
        const auto& fb = gl.framebuffers;
        const auto& slot = slots_[node.slot];
        const auto w = slot.spec.w, h = slot.spec.h;
        if (!fb.bind) {
            gl.bindTexture(GL_TEXTURE_2D, slot.texture);
            fb.copy(GL_TEXTURE_2D, 0, 0, 0, 0, 0, w, h);
            gl.bindTexture(GL_TEXTURE_2D, 0);
        } else if (slot.samples && node.kind != GraphKind::Fullscreen) {
            slot.resolve(fb);
        }
    }
};

}
