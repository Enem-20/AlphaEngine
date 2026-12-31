#include "OpenGL.hpp"
#include "GpuTimer.hpp"
#include "Programs.hpp"
#include "FrameRenderer.hpp"
#include "MeshStream.hpp"
#include "EmbeddedFrame.hpp"
#include "MaterialResources.hpp"
#include "../OverlayFills.hpp"
#include "DeferredDeletes.hpp"
#include <cstdio>

namespace Alpha::Engine::Render {
namespace {
using namespace GL;

constexpr Profile profiles[]{
    {GraphicsBackend::OpenGL33, 3, 3, true,  "#version 330 core\n"},
    {GraphicsBackend::OpenGL32, 3, 2, true,  "#version 150 core\n"},
    {GraphicsBackend::OpenGL30, 3, 0, false, "#version 130\n"},
    {GraphicsBackend::OpenGL21, 2, 1, false, "#version 120\n"},
};
constexpr auto batchSize = SpritePass::batchSize;

int swapInterval(PresentMode mode) {
    return mode == PresentMode::Immediate ? 0 : 1;
}

PresentMode currentMode(int fallback) {
    int actual{};
    if (!SDL_GL_GetSwapInterval(&actual)) {
        SDL_ClearError();
        actual = fallback;
    }
    return actual == 0 ? PresentMode::Immediate : PresentMode::Fifo;
}

struct GLWindow {
    const Profile& profile;
    PresentMode& lastMode;
    DeferredDeletes& pending;
    SDL_Window* window{};
    SDL_GLContext context{};
    GLuint program{}, indexBuffer{}, vertexBuffer{}, vao{};
    SpriteStream instances;
    MeshStream meshInstances;
    Programs programs;
    Framebuffers framebuffers;
    FrameRenderer renderer{framebuffers};
    std::unique_ptr<EmbeddedFrame> embedded;
    GpuTimer timer;
    ShaderLimits limits{};
    std::vector<GLuint> bound;
    GLint maxTextureSize{};
    int depthBits{};
    std::uint32_t msaaSamples = 1;
    MaterialBlend activeBlend = MaterialBlend::Opaque;
    std::uint64_t presented{};
    int requestedInterval = -1;
    PresentMode activeMode = PresentMode::Fifo;
    std::vector<Quad> projected;

    PFNGLGETERRORPROC getError{};
    PFNGLVIEWPORTPROC viewport{};
    PFNGLCLEARCOLORPROC clearColor{};
    PFNGLCLEARPROC clear{};
    PFNGLVERTEXATTRIB3FPROC vertexAttrib3f{};
    PFNGLVERTEXATTRIB4FVPROC vertexAttrib4fv{};
    PFNGLGENBUFFERSPROC generateBuffers{};
    PFNGLBINDBUFFERPROC bindBuffer{};
    PFNGLENABLEVERTEXATTRIBARRAYPROC enableAttribute{};
    PFNGLDISABLEVERTEXATTRIBARRAYPROC disableAttribute{};
    PFNGLVERTEXATTRIBPOINTERPROC pointer{};
    PFNGLDEPTHMASKPROC depthMask{};
    PFNGLDEPTHFUNCPROC depthFunc{};
    PFNGLCOLORMASKPROC colorMask{};
    PFNGLCULLFACEPROC cullFace{};
    PFNGLFRONTFACEPROC frontFace{};
    PFNGLPOLYGONMODEPROC polygonMode{};
    PFNGLSTENCILFUNCPROC stencilFunc{};
    PFNGLSTENCILOPPROC stencilOp{};
    PFNGLSTENCILMASKPROC stencilMask{};
    PFNGLBUFFERDATAPROC bufferData{};
    PFNGLDELETEBUFFERSPROC deleteBuffers{};
    PFNGLDRAWELEMENTSPROC drawElements{};
    PFNGLENABLEPROC enable{};
    PFNGLDISABLEPROC disable{};
    PFNGLBLENDFUNCSEPARATEPROC blendFunc{};
    PFNGLGENTEXTURESPROC genTextures{};
    PFNGLACTIVETEXTUREPROC activeTexture{};
    PFNGLBINDTEXTUREPROC bindTexture{};
    PFNGLTEXIMAGE2DPROC texImage2D{};
    PFNGLTEXSUBIMAGE2DPROC texSubImage2D{};
    PFNGLTEXPARAMETERIPROC texParameter{};
    PFNGLDELETETEXTURESPROC deleteTextures{};
    PFNGLFINISHPROC finish{};

    GLWindow(const Profile& requested, PresentMode& last, DeferredDeletes& deletes)
        : profile(requested), lastMode(last), pending(deletes) {}
    GLWindow(const GLWindow&) = delete;
    GLWindow& operator=(const GLWindow&) = delete;

    ~GLWindow() {
        if (context) {
            if (SDL_GL_GetCurrentContext() == context) {
                timer.release();
                if (embedded) embedded->release(*this);
                renderer.release(*this);
                programs.clear(programs.destroy);
                instances.release(*this);
                meshInstances.release(*this);
                if (vertexBuffer) deleteBuffers(1, &vertexBuffer);
            }
            SDL_GL_DestroyContext(context);
        }
        if (window) SDL_DestroyWindow(window);
    }

    void retire() {
        if (vertexBuffer) {
            pending.deleteBuffers(1, &vertexBuffer);
            vertexBuffer = 0;
        }
        instances.release(pending);
        meshInstances.release(pending);
        renderer.retire(pending);
        if (embedded) embedded->retire(pending);
        programs.clear([&](GLuint id) { pending.program(id); });
    }

    Status activate() {
        if (auto status = require(SDL_GL_MakeCurrent(window, context), "SDL_GL_MakeCurrent"); !status)
            return status;
        if (!pending.empty()) pending.flush(*this);
        return {};
    }

    void setPresentMode(PresentMode mode) {
        int interval = swapInterval(mode);
        if (interval == requestedInterval) {
            if (lastMode == activeMode) return;
            lastMode = activeMode;
            interval = swapInterval(activeMode);
            if (currentMode(interval) == activeMode) return;
        } else requestedInterval = interval;
        if (!SDL_GL_SetSwapInterval(interval)) {
            SDL_ClearError();
            interval = 1 - interval;
            if (!SDL_GL_SetSwapInterval(interval)) {
                SDL_ClearError();
                interval = 0;
            }
        }
        lastMode = activeMode = currentMode(interval);
    }

    Status checkGL() const {
        if (auto error = getError(); error != GL_NO_ERROR)
            return fail("OpenGL error " + std::to_string(error));
        return {};
    }

    Status createBuffers() {
        if (profile.major >= 3) {
            if (auto status = call<PFNGLGENVERTEXARRAYSPROC>("glGenVertexArrays", 1, &vao); !status)
                return status;
            if (auto status = call<PFNGLBINDVERTEXARRAYPROC>("glBindVertexArray", vao); !status)
                return status;
        }
        if (auto status = load(generateBuffers, "glGenBuffers"); !status) return status;
        if (auto status = load(bindBuffer, "glBindBuffer"); !status) return status;
        if (auto status = load(enableAttribute, "glEnableVertexAttribArray"); !status) return status;
        if (auto status = load(disableAttribute, "glDisableVertexAttribArray"); !status) return status;
        if (auto status = load(pointer, "glVertexAttribPointer"); !status) return status;
        generateBuffers(1, &vertexBuffer);
        if (!indexBuffer) {
            generateBuffers(1, &indexBuffer);
            bindBuffer(GL_ELEMENT_ARRAY_BUFFER, indexBuffer);
            std::vector<GLushort> indices;
            indices.reserve(batchSize * 6);
            for (std::size_t i = 0; i < batchSize; ++i)
                for (const auto corner : {0u, 1u, 2u, 2u, 3u, 0u})
                    indices.push_back(static_cast<GLushort>(i * 4 + corner));
            bufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(indices.size() * sizeof(GLushort)),
                       indices.data(), GL_STATIC_DRAW);
        }
        enableAttribute(0);
        enableAttribute(3);
        bindQuads();
        return {};
    }

    void bindQuads() const {
        bindBuffer(GL_ARRAY_BUFFER, vertexBuffer);
        bindBuffer(GL_ELEMENT_ARRAY_BUFFER, indexBuffer);
        disableAttribute(4);
        enableAttribute(1);
        pointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), nullptr);
        pointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(offsetof(Vertex, color)));
        pointer(3, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(offsetof(Vertex, u)));
        pointer(4, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), nullptr);
    }

    void bindMesh(const Geometry& mesh) const {
        bindBuffer(GL_ARRAY_BUFFER, mesh.buffers[0]);
        bindBuffer(GL_ELEMENT_ARRAY_BUFFER, mesh.buffers[1]);
        pointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(ModelVertex), nullptr);
        pointer(3, 2, GL_FLOAT, GL_FALSE, sizeof(ModelVertex), reinterpret_cast<void*>(offsetof(ModelVertex, u)));
        pointer(4, 3, GL_FLOAT, GL_FALSE, sizeof(ModelVertex), reinterpret_cast<void*>(offsetof(ModelVertex, nx)));
    }

    Status open(const char* title, std::uint32_t width, std::uint32_t height, PresentMode mode,
                int depth, std::uint32_t samples, GLWindow* primary = nullptr) {
        if (primary) {
            if (auto status = primary->activate(); !status) return status;
            primary->finish();
            if (primary->embedded) embedded = std::make_unique<EmbeddedFrame>();
        }
        if (embedded) {
            width = std::min(width, FrameOutput::maxWidth);
            height = std::min(height, FrameOutput::maxHeight);
        }
        SDL_GL_ResetAttributes();
        const bool configured =
            SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, profile.major) &&
            SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, profile.minor) &&
            SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, profile.core ? SDL_GL_CONTEXT_PROFILE_CORE : 0) &&
            SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, depth) &&
            SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, depth == 24 ? 8 : 0) &&
            SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, samples > 1) &&
            SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, samples > 1 ? static_cast<int>(samples) : 0) &&
            SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1) &&
            SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, primary ? 1 : 0);
        if (auto status = require(configured, "SDL_GL_SetAttribute"); !status) return status;
        const auto createWindow = [&] {
            return SDL_CreateWindow(title, static_cast<int>(width), static_cast<int>(height),
                                    SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN);
        };
        window = createWindow();
        // Some window systems expose only RGB visuals for opaque windows.
        // Keep the requested depth, stencil and MSAA, and retain RGBA in render targets.
        if (!window && SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 0)) {
            SDL_ClearError();
            window = createWindow();
        }
        if (window) context = SDL_GL_CreateContext(window);
        auto created = require(context != nullptr, window ? "SDL_GL_CreateContext" : "SDL_CreateWindow");
        if (primary) SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 0);
        if (!created) return created;
        if (auto status = load(getError, "glGetError"); !status) return status;
        getError();
        depthBits = depth;
        int actualDepth{};
        if (!SDL_GL_GetAttribute(SDL_GL_DEPTH_SIZE, &actualDepth) || actualDepth < 16)
            return fail("OpenGL requires at least 16 depth bits");
        auto version = call<PFNGLGETSTRINGPROC>("glGetString", GL_VERSION);
        if (!version) return std::unexpected(std::move(version).error());
        int major{}, minor{};
        if (!*version || std::sscanf(reinterpret_cast<const char*>(*version), "%d.%d", &major, &minor) != 2 ||
            major < profile.major || (major == profile.major && minor < profile.minor))
            return fail("driver returned an older or non-desktop OpenGL context");
        if (profile.core) {
            GLint mask{};
            if (auto status = call<PFNGLGETINTEGERVPROC>("glGetIntegerv", GL_CONTEXT_PROFILE_MASK, &mask); !status)
                return status;
            if (!(mask & GL_CONTEXT_CORE_PROFILE_BIT))
                return fail("driver did not supply a core profile");
        }

        if (auto status = load(viewport, "glViewport"); !status) return status;
        if (auto status = load(clearColor, "glClearColor"); !status) return status;
        if (auto status = load(clear, "glClear"); !status) return status;
        if (auto status = load(vertexAttrib3f, "glVertexAttrib3f"); !status) return status;
        if (auto status = load(vertexAttrib4fv, "glVertexAttrib4fv"); !status) return status;
        if (auto status = load(depthMask, "glDepthMask"); !status) return status;
        if (auto status = load(depthFunc, "glDepthFunc"); !status) return status;
        if (auto status = load(colorMask, "glColorMask"); !status) return status;
        if (auto status = load(cullFace, "glCullFace"); !status) return status;
        if (auto status = load(frontFace, "glFrontFace"); !status) return status;
        if (auto status = load(polygonMode, "glPolygonMode"); !status) return status;
        if (auto status = load(stencilFunc, "glStencilFunc"); !status) return status;
        if (auto status = load(stencilOp, "glStencilOp"); !status) return status;
        if (auto status = load(stencilMask, "glStencilMask"); !status) return status;
        depthFunc(GL_LEQUAL);
        if (auto status = load(bufferData, "glBufferData"); !status) return status;
        if (auto status = load(deleteBuffers, "glDeleteBuffers"); !status) return status;
        if (auto status = load(drawElements, "glDrawElements"); !status) return status;
        if (auto status = load(enable, "glEnable"); !status) return status;
        if (auto status = load(disable, "glDisable"); !status) return status;
        if (auto status = load(blendFunc, "glBlendFuncSeparate"); !status) return status;
        if (auto status = load(genTextures, "glGenTextures"); !status) return status;
        if (auto status = load(activeTexture, "glActiveTexture"); !status) return status;
        if (auto status = load(bindTexture, "glBindTexture"); !status) return status;
        if (auto status = load(texImage2D, "glTexImage2D"); !status) return status;
        if (auto status = load(texSubImage2D, "glTexSubImage2D"); !status) return status;
        if (auto status = load(texParameter, "glTexParameteri"); !status) return status;
        if (auto status = load(deleteTextures, "glDeleteTextures"); !status) return status;
        if (auto status = load(finish, "glFinish"); !status) return status;
        PFNGLGETINTEGERVPROC query{};
        if (auto status = load(query, "glGetIntegerv"); !status) return status;
        if (samples > 1) {
            GLint buffers{}, actual{};
            query(GL_SAMPLE_BUFFERS, &buffers);
            query(GL_SAMPLES, &actual);
            if (buffers < 1 || actual != static_cast<GLint>(samples))
                return fail("OpenGL supplied " + std::to_string(actual) + " samples");
            enable(GL_MULTISAMPLE);
        } else disable(GL_MULTISAMPLE);
        msaaSamples = samples;
        GLint units{}, components{};
        query(GL_MAX_TEXTURE_SIZE, &maxTextureSize);
        query(GL_MAX_TEXTURE_IMAGE_UNITS, &units);
        query(GL_MAX_FRAGMENT_UNIFORM_COMPONENTS, &components);
        if (auto status = checkGL(); !status) return status;
        if (units < 1 || components < 1) return fail("Invalid OpenGL fragment shader limits");
        limits = {static_cast<std::size_t>(components), static_cast<std::size_t>(units - 1)};
        query(GL_MAX_VERTEX_UNIFORM_COMPONENTS, &components);
        if (components < 1) return fail("Invalid OpenGL vertex shader limit");
        limits.vertexWords = static_cast<std::size_t>(components);
        GLint attributes{};
        query(GL_MAX_VERTEX_ATTRIBS, &attributes);
        if (attributes < 9) return fail("OpenGL needs nine vertex attributes for mesh drawing");
        limits.vertexAttributes = static_cast<std::uint32_t>(attributes);
        limits.wireframe = true;
        int stencilBits{};
        limits.stencil = depth == 24 && SDL_GL_GetAttribute(SDL_GL_STENCIL_SIZE, &stencilBits) &&
            stencilBits >= 8 && (profile.major >= 3 || SDL_GL_ExtensionSupported("GL_ARB_framebuffer_object") ||
                                 SDL_GL_ExtensionSupported("GL_EXT_packed_depth_stencil"));
        if (primary && primary->limits.stencil != limits.stencil) return fail("Different stencil support across windows");
        bound.resize(static_cast<std::size_t>(units));
        if (primary) {
            program = primary->program;
            indexBuffer = primary->indexBuffer;
            auto shared = call<PFNGLISBUFFERPROC>("glIsBuffer", indexBuffer);
            if (!shared) return std::unexpected(std::move(shared).error());
            if (!*shared) return fail("OpenGL contexts do not share buffers");
        } else {
            auto linked = createProgram(profile);
            if (!linked) return std::unexpected(std::move(linked).error());
            program = *linked;
        }
        if (auto status = programs.init(program, profile); !status) return status;
        programs.use(program);
        activeTexture(GL_TEXTURE0);
        if (auto status = createBuffers(); !status) return status;
        instances.init(*this);
        meshInstances.init(*this);
        if (auto status = checkGL(); !status) return status;
        if (embedded) {
            activeMode = PresentMode::Immediate;
            return embedded->open(*this, width, height);
        }
        setPresentMode(mode);
        return require(SDL_ShowWindow(window), "SDL_ShowWindow");
    }

    void setBlend(MaterialBlend mode) {
        if (activeBlend == mode) return;
        if (mode == MaterialBlend::Opaque) disable(GL_BLEND);
        else {
            if (activeBlend == MaterialBlend::Opaque) enable(GL_BLEND);
            const auto src = mode == MaterialBlend::Multiply ? GL_DST_COLOR :
                mode == MaterialBlend::Premultiplied || mode == MaterialBlend::Screen ? GL_ONE : GL_SRC_ALPHA;
            const auto dst = mode == MaterialBlend::Multiply ? GL_ZERO : mode == MaterialBlend::Additive ? GL_ONE :
                mode == MaterialBlend::Screen ? GL_ONE_MINUS_SRC_COLOR : GL_ONE_MINUS_SRC_ALPHA;
            blendFunc(src, dst, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        }
        activeBlend = mode;
    }

    Status drawCurrent(const Host& host, std::span<const Quad> sorted, const DrawList& list,
                       SpriteStaging& staging, const WindowView& view, GpuProfile::Request request) {
        auto render = [&](int width, int height) {
            const bool timed = request && timer.begin(profile, request);
            auto status = renderer.draw(*this, host, sorted, list, staging, view, width, height);
            if (!status) instances.invalidate();
            if (timed) timer.end();
            return status;
        };
        if (embedded) {
            if (auto status = embedded->draw(*this, render); !status) return status;
        } else {
            setPresentMode(view.presentMode);
            int width{}, height{};
            auto size = require(SDL_GetWindowSizeInPixels(window, &width, &height), "SDL_GetWindowSizeInPixels");
            if (!size) return size;
            if (width <= 0 || height <= 0) return {};
            if (auto status = render(width, height); !status) return status;
            if (auto status = require(SDL_GL_SwapWindow(window), "SDL_GL_SwapWindow"); !status) return status;
        }
        ++presented;
        return {};
    }

    void raster(const RasterState& old, const RasterState& next, bool flipped) const {
        constexpr GLenum tests[]{GL_ALWAYS, GL_NEVER, GL_LESS, GL_EQUAL, GL_LEQUAL, GL_GREATER,
                                  GL_NOTEQUAL, GL_GEQUAL, GL_ALWAYS, GL_ALWAYS};
        constexpr GLenum ops[]{GL_KEEP, GL_ZERO, GL_REPLACE, GL_INCR, GL_DECR, GL_INVERT, GL_INCR_WRAP, GL_DECR_WRAP};
        if (next.depth != old.depth) {
            if (next.depth == Compare::Off) disable(GL_DEPTH_TEST);
            else {
                if (old.depth == Compare::Off) enable(GL_DEPTH_TEST);
                depthFunc(tests[std::to_underlying(next.depth)]);
            }
        }
        if (next.depthWrite != old.depthWrite) depthMask(next.depthWrite ? GL_TRUE : GL_FALSE);
        if (next.colorMask != old.colorMask) {
            auto mask = next.colorMask;
            colorMask(mask & 1, (mask >> 1) & 1, (mask >> 2) & 1, (mask >> 3) & 1);
        }
        if (next.cull != old.cull) {
            if (next.cull == CullMode::None) disable(GL_CULL_FACE);
            else {
                if (old.cull == CullMode::None) enable(GL_CULL_FACE);
                cullFace(next.cull == CullMode::Front ? GL_FRONT : GL_BACK);
            }
        }
        if (old.clockwise != next.clockwise || old.cull != next.cull)
            frontFace(next.clockwise != flipped ? GL_CW : GL_CCW);
        if (next.wireframe != old.wireframe) polygonMode(GL_FRONT_AND_BACK, next.wireframe ? GL_LINE : GL_FILL);
        if (next.stencil != Compare::Off) {
            if (old.stencil == Compare::Off) enable(GL_STENCIL_TEST);
            stencilFunc(tests[std::to_underlying(next.stencil)], next.reference, next.readMask);
            stencilOp(ops[std::to_underlying(next.fail)], ops[std::to_underlying(next.depthFail)],
                      ops[std::to_underlying(next.pass)]);
        } else if (old.stencil != Compare::Off) disable(GL_STENCIL_TEST);
        if (old.writeMask != next.writeMask) stencilMask(next.writeMask);
    }
};

}

struct OpenGL::Impl {
    const Host& host;
    PresentMode lastMode = PresentMode::Fifo;
    DeferredDeletes pending;
    std::unique_ptr<GLWindow> main;
    std::map<WindowId, GLWindow> extra;
    SpriteStaging staging;
    OverlayFills fills;
    MaterialResources resources;
    DrawList list;
    struct Draw {
        GLWindow* target;
        const WindowView* view;
        std::span<const Quad> quads;
    };
    std::vector<Draw> draws;

    Status idle() {
        return resources.idle([&](auto collect) -> Status {
            auto* active = main.get();
            const auto context = SDL_GL_GetCurrentContext();
            if (context != main->context) {
                auto it = std::ranges::find_if(extra, [&](const auto& pair) { return pair.second.context == context; });
                if (it != extra.end()) active = &it->second;
                else if (auto status = main->activate(); !status) return status;
            }
            collect(*active);
            return active->checkGL();
        });
    }

    explicit Impl(const Host& host) : host(host) {}
    ~Impl() {
        extra.clear();
        if (main && (SDL_GL_GetCurrentContext() == main->context || main->activate())) {
            pending.flush(*main);
            resources.clear(*main);
        }
        main.reset();
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
    }
};

OpenGL::OpenGL() = default;

Status OpenGL::open(const Host& host, FrameOutput output) {
    SDL_SetMainReady();
    if (auto status = require(SDL_InitSubSystem(SDL_INIT_VIDEO), "SDL_InitSubSystem"); !status)
        return status;
    auto state = std::make_unique<Impl>(host);
    const auto requested = host.graphics.backend;
    const bool automatic = requested == GraphicsBackend::Auto || requested == GraphicsBackend::OpenGL ||
                           (output.publish && !accepts(requested));
    std::string errors;
    for (const auto& profile : profiles) {
        if (!automatic && requested != profile.backend) continue;
        for (auto samples = host.msaaSamples; samples; samples /= 2) {
            for (int depth : {24, 16}) {
                auto candidate = std::make_unique<GLWindow>(profile, state->lastMode, state->pending);
                if (output.publish) candidate->embedded = std::make_unique<EmbeddedFrame>(output);
                auto result = candidate->open(host.windowTitle, host.width, host.height, host.presentMode, depth, samples);
                if (result) {
                    state->main = std::move(candidate);
                    impl_ = std::move(state);
                    return {};
                }
                errors += " GL " + std::to_string(profile.major) + "." + std::to_string(profile.minor) +
                          " depth " + std::to_string(depth) + " samples " + std::to_string(samples) + ": " + result.error();
            }
        }
    }
    return fail("Cannot initialize OpenGL." + errors);
}

OpenGL::~OpenGL() = default;
GraphicsBackend OpenGL::backend() const noexcept { return impl_->main->profile.backend; }
std::uint32_t OpenGL::activeMsaaSamples() const noexcept { return impl_ ? impl_->main->msaaSamples : 1; }
ShaderLimits OpenGL::limits() const noexcept {
    if (!impl_) return {0, 0};
    auto result = impl_->main->limits;
    for (const auto& [_, target] : impl_->extra) {
        result.words = std::min(result.words, target.limits.words);
        result.vertexWords = std::min(result.vertexWords, target.limits.vertexWords);
        result.samplers = std::min(result.samplers, target.limits.samplers);
        result.vertexAttributes = std::min(result.vertexAttributes, target.limits.vertexAttributes);
    }
    return result;
}
SDL_Window* OpenGL::mainWindow() const noexcept { return impl_->main->window; }

Result<SDL_Window*> OpenGL::addWindow(WindowId id, const char* title, std::uint32_t width, std::uint32_t height,
                                      PresentMode mode) {
    auto [it, inserted] = impl_->extra.try_emplace(id, impl_->main->profile, impl_->lastMode, impl_->pending);
    if (!inserted) return fail("Duplicate OpenGL window ID");
    auto result = it->second.open(title, width, height, mode, impl_->main->depthBits,
                                  impl_->main->msaaSamples, impl_->main.get());
    if (!result) {
        impl_->extra.erase(it);
        return std::unexpected(std::move(result).error());
    }
    return it->second.window;
}

Status OpenGL::removeWindow(WindowId id) {
    auto it = impl_->extra.find(id);
    if (it == impl_->extra.end()) return fail("Unknown secondary OpenGL window");
    if (auto status = it->second.activate(); !status) {
        it->second.retire();
        impl_->extra.erase(it);
        (void)impl_->main->activate();
        return status;
    }
    impl_->extra.erase(it);
    return {};
}

std::uint64_t OpenGL::presentedFrames(WindowId id) const noexcept {
    const auto it = impl_->extra.find(id);
    return it == impl_->extra.end() ? impl_->main->presented : it->second.presented;
}

PresentMode OpenGL::activePresentMode(WindowId id) const noexcept {
    const auto it = impl_->extra.find(id);
    return it == impl_->extra.end() ? impl_->main->activeMode : it->second.activeMode;
}

Status OpenGL::draw(std::span<Quad> sorted, std::span<const WindowView> views) {
    auto& draws = impl_->draws;
    struct Frame {
        std::vector<Impl::Draw>& draws;
        DrawList& list;
        ~Frame() {
            for (auto& draw : draws) draw.target->projected.clear();
            draws.clear();
            list.clear();
        }
    } frame{draws, impl_->list};
    bool project = false;
    for (const auto& view : views) {
        auto* target = impl_->main.get();
        if (view.window != target->window) {
            const auto it = impl_->extra.find(view.id);
            if (it == impl_->extra.end() || it->second.window != view.window) return fail("Unknown OpenGL window");
            target = &it->second;
        }
        if ((SDL_GetWindowFlags(target->window) & SDL_WINDOW_MINIMIZED) && !target->embedded) {
            if (target->requestedInterval != swapInterval(view.presentMode)) {
                if (auto status = target->activate(); !status) return status;
                target->setPresentMode(view.presentMode);
            }
            continue;
        }
        draws.push_back({target, &view, sorted});
        project |= view.camera != Camera2D{};
    }
    if (draws.empty()) return impl_->idle();
    impl_->fills.batch(sorted);
    if (project && !sorted.empty()) {
        const auto prepare = [&](std::size_t i) noexcept {
            auto& draw = draws[i];
            draw.quads = draw.view->project(sorted, draw.target->projected);
        };
        if (draws.size() == 1) draws.front().view->projectInPlace(sorted);
        else if (auto status = impl_->host.jobs.parallelFor(draws.size(), prepare, 1); !status) return status;
    }
    const auto profile = GpuProfile::request(impl_->host.gpuProfile);
    for (const auto& draw : draws) {
        if (auto status = draw.target->activate(); !status) return status;
        if (&draw == &draws.front()) {
            auto status = impl_->resources.prepare(*draw.target, sorted, limits(), !impl_->extra.empty(), impl_->list);
            if (!status) return status;
        }
        const auto request = draw.target == impl_->main.get() ? profile : GpuProfile::Request{};
        if (auto status = draw.target->drawCurrent(impl_->host, draw.quads, impl_->list, impl_->staging, *draw.view, request);
            !status)
            return status;
    }
    if (profile.sampleMemory) {
        auto usage = impl_->resources.memory();
        usage.targets = impl_->main->renderer.targetBytes();
        for (const auto& [_, output] : impl_->extra) usage.targets += output.renderer.targetBytes();
        profile.publishMemory(usage);
    }
    return {};
}

}
