#include "OpenGL.hpp"
#include "GraphTargets.hpp"
#include <cstdio>
#include <limits>

namespace Alpha::Engine::Render {
namespace {
using namespace GL;

struct Vertex {
    float x, y;
    std::array<float, 4> color;
    float u, v;
};

struct Geometry {
    std::array<GLuint, 2> buffers{};
    GLsizei indexCount{};
    bool used{};
};

struct DrawRange {
    std::size_t end;
    std::size_t firstSampler;
    GLuint albedo;
    MaterialBlend blend;
    const ShaderDraw* shader;
    const Geometry* mesh;
    GLuint attributes{};
    LinkedProgram* linked{};
};

constexpr Profile profiles[]{
    {GraphicsBackend::OpenGL33, 3, 3, true,  "#version 330 core\n"},
    {GraphicsBackend::OpenGL32, 3, 2, true,  "#version 150 core\n"},
    {GraphicsBackend::OpenGL30, 3, 0, false, "#version 130\n"},
    {GraphicsBackend::OpenGL21, 2, 1, false, "#version 120\n"},
};
constexpr std::size_t batchSize = 8192;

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

struct GLWindow;

struct Scene {
    std::span<const Quad> sorted;
    std::span<const DrawRange> ranges;
    std::span<const GLuint> samplers;
    std::vector<Vertex>& vertices;
    int width, height;
};

constexpr Vertex fullscreen[]{
    {0,0,{},0,0}, {1,0,{},1,0}, {1,1,{},1,1}, {0,1,{},0,1}
};

class PostProcess {
    const Framebuffers& fb;
    std::array<GLuint, 2> textures{}, framebuffers{};
    std::vector<GLuint> shaders;
    int width{}, height{};
    GLsizei count{};

    Status resize(const GLWindow&, int, int, GLsizei);

public:
    explicit PostProcess(const Framebuffers& f) : fb(f) {}
    Status prepare(GLWindow&, const Host&, std::span<const PostEffect>, int, int);
    void draw(GLWindow&, std::span<const PostEffect>) const;
    void release(PFNGLDELETETEXTURESPROC deleteTextures, bool current = true);
};

struct GLWindow {
    const Profile& profile;
    PresentMode& lastMode;
    SDL_Window* window{};
    SDL_GLContext context{};
    GLuint program{}, indexBuffer{}, vertexBuffer{};
    Programs programs;
    Framebuffers framebuffers;
    PostProcess post{framebuffers};
    GraphTargets targets;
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
    PFNGLTEXPARAMETERIPROC texParameter{};
    PFNGLDELETETEXTURESPROC deleteTextures{};
    PFNGLFINISHPROC finish{};

    GLWindow(const Profile& requested, PresentMode& last) : profile(requested), lastMode(last) {}
    GLWindow(const GLWindow&) = delete;
    GLWindow& operator=(const GLWindow&) = delete;

    ~GLWindow() {
        if (context) {
            if (SDL_GL_GetCurrentContext() == context) {
                post.release(deleteTextures);
                targets.release(*this);
                programs.clear(programs.destroy);
                if (vertexBuffer) deleteBuffers(1, &vertexBuffer);
            }
            SDL_GL_DestroyContext(context);
        }
        if (window) SDL_DestroyWindow(window);
    }

    Status activate() const {
        return require(SDL_GL_MakeCurrent(window, context), "SDL_GL_MakeCurrent");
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
            GLuint vao{};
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

    void streamQuads(std::span<const Quad> batch, std::vector<Vertex>& vertices) const {
        vertices.clear();
        vertices.reserve(batch.size() * 4);
        for (const auto& quad : batch) {
            if (quad.mesh) continue;
            if (quad.triangle) {
                for (unsigned i : {0u, 1u, 2u, 2u}) {
                    const auto [u, v] = quad.texCoord(i);
                    vertices.push_back({quad.xy[2*i], quad.xy[2*i+1], quad.color, u, v});
                }
                continue;
            }
            const auto [u, v, du, dv] = quad.uv;
            vertices.push_back({quad.xy[0], quad.xy[1], quad.color, u, v});
            vertices.push_back({quad.xy[2], quad.xy[3], quad.color, u + du, v});
            vertices.push_back({quad.xy[4], quad.xy[5], quad.color, u + du, v + dv});
            vertices.push_back({quad.xy[6], quad.xy[7], quad.color, u, v + dv});
        }
        bufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertices.size() * sizeof(Vertex)),
                   vertices.data(), GL_STREAM_DRAW);
    }

    Status open(const char* title, std::uint32_t width, std::uint32_t height, PresentMode mode,
                int depth, std::uint32_t samples, GLWindow* primary = nullptr) {
        if (primary) {
            if (auto status = primary->activate(); !status) return status;
            primary->finish();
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
        window = SDL_CreateWindow(title, static_cast<int>(width), static_cast<int>(height),
                                  SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN);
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
        if (auto status = programs.init(program); !status) return status;
        programs.use(program);
        activeTexture(GL_TEXTURE0);
        if (auto status = createBuffers(); !status) return status;
        if (auto status = checkGL(); !status) return status;
        setPresentMode(mode);
        return require(SDL_ShowWindow(window), "SDL_ShowWindow");
    }

    Result<GLuint> upload(const Texture* pixels, MaterialFilter filter) const {
        constexpr std::uint8_t white[]{255, 255, 255, 255};
        const auto width = pixels ? pixels->width : 1u;
        const auto height = pixels ? pixels->height : 1u;
        if (!width || !height || width > static_cast<unsigned>(maxTextureSize) ||
            height > static_cast<unsigned>(maxTextureSize) ||
            (pixels && pixels->pixels.size() != std::uint64_t{width} * height * 4))
            return fail("Invalid or unsupported OpenGL material texture size");

        GLuint texture{};
        genTextures(1, &texture);
        bindTexture(GL_TEXTURE_2D, texture);
        const GLint sampling = filter == MaterialFilter::Nearest ? GL_NEAREST : GL_LINEAR;
        texParameter(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, sampling);
        texParameter(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, sampling);
        texParameter(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        texParameter(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
        texImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, static_cast<GLsizei>(width), static_cast<GLsizei>(height),
                   0, GL_RGBA, GL_UNSIGNED_BYTE, pixels ? pixels->pixels.data() : white);
        bindTexture(GL_TEXTURE_2D, 0);
        if (auto status = checkGL(); !status) {
            deleteTextures(1, &texture);
            return std::unexpected(std::move(status).error());
        }
        return texture;
    }

    Result<Geometry> upload(const Model& data) const {
        if (data.vertices.empty() || data.indices.empty() || data.indices.size() % 3 ||
            data.indices.size() > std::size_t(std::numeric_limits<GLsizei>::max()) ||
            data.vertices.size() > std::size_t(std::numeric_limits<GLsizeiptr>::max()) / sizeof(ModelVertex) ||
            data.indices.size() > std::size_t(std::numeric_limits<GLsizeiptr>::max()) / sizeof(std::uint32_t) ||
            std::ranges::any_of(data.indices, [&](auto index) { return index >= data.vertices.size(); }))
            return fail("Invalid OpenGL model geometry");
        Geometry result{};
        result.indexCount = static_cast<GLsizei>(data.indices.size());
        generateBuffers(2, result.buffers.data());
        bindBuffer(GL_ARRAY_BUFFER, result.buffers[0]);
        bufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(data.vertices.size_bytes()),
                   data.vertices.data(), GL_STATIC_DRAW);
        bindBuffer(GL_ELEMENT_ARRAY_BUFFER, result.buffers[1]);
        bufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(data.indices.size_bytes()),
                   data.indices.data(), GL_STATIC_DRAW);
        bindBuffer(GL_ARRAY_BUFFER, vertexBuffer);
        bindBuffer(GL_ELEMENT_ARRAY_BUFFER, indexBuffer);
        if (auto status = checkGL(); !status) {
            deleteBuffers(2, result.buffers.data());
            return std::unexpected(std::move(status).error());
        }
        return result;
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

    Status drawCurrent(const Host& host, std::span<const Quad> sorted, std::span<DrawRange> ranges,
                       std::span<const GLuint> samplers, std::vector<Vertex>& vertices,
                       const WindowView& view, bool custom) {
        setPresentMode(view.presentMode);
        int width{}, height{};
        auto size = require(SDL_GetWindowSizeInPixels(window, &width, &height), "SDL_GetWindowSizeInPixels");
        if (!size) return size;
        if (width <= 0 || height <= 0) return {};
        if (custom) {
            const ShaderProgram* last{};
            LinkedProgram* linked{};
            for (auto& range : ranges) {
                if (!range.shader) continue;
                if (last != range.shader->program) {
                    last = range.shader->program;
                    auto resolved = programs.resolve(host, profile, *last);
                    if (!resolved) {
                        programs.collect();
                        return std::unexpected(std::move(resolved).error());
                    }
                    linked = *resolved;
                }
                range.linked = linked;
            }
        }
        static const FrameStyle defaults;
        const auto& style = view.style ? *view.style : defaults;
        Status prepared;
        if (style.graph) {
            post.release(deleteTextures);
            prepared = targets.prepare(*this, host, *style.graph, width, height);
        } else {
            targets.release(*this);
            prepared = post.prepare(*this, host, style.effects, width, height);
        }
        programs.collect();
        if (!prepared) return prepared;
        const auto overlay = OverlayRange::select(ranges, view.id, [&](const DrawRange& range) {
            return sorted[range.end - 1].overlayWindow;
        });
        const Scene scene{sorted, ranges.first(overlay.sceneEnd), samplers, vertices, width, height};
        if (style.graph) drawGraph(scene, style);
        else {
            viewport(0, 0, width, height);
            clearScene(style.background);
            drawScene(scene);
            if (!style.effects.empty()) post.draw(*this, style.effects);
        }
        if (overlay.first != overlay.end) {
            const auto first = overlay.first ? ranges[overlay.first - 1].end : 0;
            auto ui = scene;
            ui.ranges = ranges.subspan(overlay.first, overlay.end - overlay.first);
            drawScene(ui, nullptr, 0, first);
        }
        if (auto status = checkGL(); !status) return status;
        if (auto status = require(SDL_GL_SwapWindow(window), "SDL_GL_SwapWindow"); !status) return status;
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

    void clearScene(const std::array<float, 4>& bg) const {
        clearColor(bg[0], bg[1], bg[2], bg[3]);
        clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | (limits.stencil ? GL_STENCIL_BUFFER_BIT : 0));
    }

    void drawScene(const Scene& scene, const GraphNode* node = nullptr, GLuint input = 0, std::size_t start = 0) {
        const auto& [sorted, all, samplers, vertices, width, height] = scene;
        auto ranges = all;
        float targetWidth = width, targetHeight = height;
        if (node) {
            auto lower = [&](std::uint64_t pass) {
                return std::ranges::lower_bound(all, pass, {}, [&](const DrawRange& range) {
                    return sorted[range.end - 1].pass;
                });
            };
            const auto begin = lower(node->firstPass);
            const auto end = lower(std::uint64_t{node->firstPass} + node->passCount);
            if (begin == end) return;
            if (begin != all.begin()) start = (begin - 1)->end;
            ranges = {begin, end};
            const auto extent = node->extent.size(width, height);
            targetWidth = static_cast<float>(extent[0]);
            targetHeight = static_cast<float>(extent[1]);
        }
        const float flip = node ? -1.f : 1.f;
        GLuint activeUnit{}, highestUnit{}, activeProgram = program;
        auto bind = [&](GLuint unit, GLuint texture) {
            if (bound[unit] == texture) return;
            if (activeUnit != unit) {
                activeTexture(GL_TEXTURE0 + unit);
                activeUnit = unit;
            }
            bindTexture(GL_TEXTURE_2D, texture);
            bound[unit] = texture;
        };
        auto material = [&](const DrawRange& range) {
            bind(0, input ? input : range.albedo);
            const auto next = range.linked ? range.linked->id : program;
            if (activeProgram != next) {
                programs.use(next);
                activeProgram = next;
            }
            if (range.linked) {
                const auto count = static_cast<GLuint>(range.shader->textures.size());
                highestUnit = std::max(highestUnit, count);
                for (GLuint i = 0; i < count; ++i)
                    bind(i + 1, samplers[range.firstSampler + i]);
                programs.upload(*range.linked, *range.shader);
            }
            setBlend(range.blend);
        };
        constexpr RasterState defaults{.depth = Compare::Off, .depthWrite = 1};
        RasterState active = defaults;
        GLuint extraBuffer{};
        std::size_t extraCount{};
        auto extras = [&](GLuint buffer, const VertexStream* stream) {
            if (extraBuffer == buffer) return;
            extraBuffer = buffer;
            const auto count = stream ? stream->widths.size() : 0;
            bindBuffer(GL_ARRAY_BUFFER, vertexBuffer);
            for (std::size_t j = count; j < extraCount; ++j) {
                disableAttribute(9 + j);
                pointer(9 + j, 1, GL_FLOAT, GL_FALSE, sizeof(Vertex), nullptr);
            }
            if (stream) {
                bindBuffer(GL_ARRAY_BUFFER, buffer);
                std::size_t offset{};
                for (std::size_t j = 0; j < count; ++j) {
                    if (j >= extraCount) enableAttribute(9 + j);
                    pointer(9 + j, stream->widths[j], GL_FLOAT, GL_FALSE, stream->stride * sizeof(float),
                            reinterpret_cast<void*>(offset));
                    offset += stream->widths[j] * sizeof(float);
                }
            }
            extraCount = count;
        };
        const Geometry* current{};
        std::size_t first = start, streamEnd{}, streamIndex{};
        for (const auto& range : ranges) {
            const auto& item = sorted[first];
            auto state = item.state;
            if (state.depth == Compare::Auto) state.depth = item.world() ? Compare::LessEqual : Compare::Off;
            if (state.depthWrite < 0)
                state.depthWrite = item.world() && range.blend == MaterialBlend::Opaque && state.depth != Compare::Off;
            if (state.depth == Compare::Off && state.depthWrite) state.depth = Compare::Always;
            if (active != state) {
                raster(active, state, node != nullptr);
                active = state;
            }
            extras(range.attributes, item.mesh ? item.mesh->stream : nullptr);
            material(range);
            if (range.mesh) {
                if (!current) {
                    disableAttribute(1);
                    enableAttribute(4);
                    vertexAttrib3f(2, 0, 0, flip);
                }
                if (current != range.mesh) {
                    current = range.mesh;
                    bindMesh(*current);
                }
                const auto values = item.world() ? meshConstants(item, targetWidth, targetHeight)
                                                 : meshConstants(item, width, height);
                vertexAttrib4fv(1, values.color.data());
                vertexAttrib4fv(5, values.rowX.data());
                vertexAttrib4fv(6, values.rowY.data());
                vertexAttrib4fv(7, values.rowW.data());
                vertexAttrib4fv(8, values.uv.data());
                drawElements(GL_TRIANGLES, current->indexCount, GL_UNSIGNED_INT, nullptr);
                first = range.end;
                continue;
            }
            if (first == start || current) {
                if (current) bindQuads();
                current = nullptr;
                vertexAttrib3f(2, 2.f / width, -2.f / height, flip);
            }
            while (first < range.end) {
                if (first >= streamEnd) {
                    const auto count = std::min(batchSize, ranges.back().end - first);
                    streamQuads(sorted.subspan(first, count), vertices);
                    streamEnd = first + count;
                    streamIndex = 0;
                }
                const auto count = std::min(range.end, streamEnd) - first;
                const auto offset = streamIndex * 6 * sizeof(GLushort);
                drawElements(GL_TRIANGLES, static_cast<GLsizei>(count * 6), GL_UNSIGNED_SHORT,
                             reinterpret_cast<const void*>(offset));
                first += count;
                streamIndex += count;
            }
        }
        if (current) bindQuads();
        extras(0, nullptr);
        if (active != defaults) raster(active, defaults, node != nullptr);
        if (activeProgram != program) programs.use(program);
        for (GLuint unit = 0; unit <= highestUnit; ++unit) bind(unit, 0);
        if (activeUnit) activeTexture(GL_TEXTURE0);
    }

    void drawGraph(const Scene& scene, const FrameStyle& style) {
        const auto& graph = *style.graph;
        constexpr std::array white{1.f, 1.f, 1.f, 1.f};
        bool quadReady = false;
        for (std::size_t i = 0; i < graph.nodes.size(); ++i) {
            const auto& node = graph.nodes[i];
            targets.begin(*this, node, scene.width, scene.height);
            if (node.kind != GraphKind::Fullscreen) {
                quadReady = false;
                clearScene(node.kind == GraphKind::Depth ? white : style.background);
                drawScene(scene, &node, node.inputs.empty() ? 0 : targets.input(graph, node.inputs[0]));
            } else {
                const auto& bg = style.background;
                clearColor(bg[0], bg[1], bg[2], bg[3]);
                clear(GL_COLOR_BUFFER_BIT);
                if (!quadReady) {
                    bufferData(GL_ARRAY_BUFFER, sizeof(fullscreen), fullscreen, GL_STREAM_DRAW);
                    setBlend(MaterialBlend::Opaque);
                    quadReady = true;
                }
                const auto count = node.program ? node.inputs.size() : 1;
                for (std::size_t unit = 0; unit < count; ++unit) {
                    if (unit) activeTexture(GL_TEXTURE0 + static_cast<GLuint>(unit));
                    bindTexture(GL_TEXTURE_2D, targets.input(graph, node.inputs[unit]));
                }
                programs.use(targets.shader(i));
                vertexAttrib3f(2, 2.f, -2.f, node.slot == UINT32_MAX ? 1.f : -1.f);
                disableAttribute(1);
                vertexAttrib4fv(1, node.program ? node.params.data() : white.data());
                drawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, nullptr);
                enableAttribute(1);
                programs.use(program);
                for (std::size_t unit = count; unit > 0; --unit) {
                    bindTexture(GL_TEXTURE_2D, 0);
                    if (unit > 1) activeTexture(GL_TEXTURE0 + static_cast<GLuint>(unit - 2));
                }
            }
            targets.resolve(*this, node);
        }
    }
};

void PostProcess::release(PFNGLDELETETEXTURESPROC deleteTextures, bool current) {
    if (!count) return;
    if (fb.blit && current) fb.destroy(count, framebuffers.data());
    deleteTextures(count, textures.data());
    count = 0;
}

Status PostProcess::resize(const GLWindow& gl, int w, int h, GLsizei images) {
    if (w == width && h == height && images == count) return {};
    if (w > gl.maxTextureSize || h > gl.maxTextureSize)
        return fail("OpenGL post-processing exceeds the maximum texture size");
    release(gl.deleteTextures);
    width = w;
    height = h;
    count = images;
    gl.genTextures(count, textures.data());
    if (fb.blit) fb.generate(count, framebuffers.data());
    bool complete = true;
    for (int i = 0; i < count; ++i) {
        gl.bindTexture(GL_TEXTURE_2D, textures[i]);
        gl.texImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        gl.texParameter(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        gl.texParameter(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        gl.texParameter(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        gl.texParameter(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        if (fb.blit) {
            fb.bind(GL_FRAMEBUFFER, framebuffers[i]);
            fb.attach(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, textures[i], 0);
            complete = fb.check(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
            if (!complete) break;
        }
    }
    if (fb.blit) fb.bind(GL_FRAMEBUFFER, 0);
    gl.bindTexture(GL_TEXTURE_2D, 0);
    auto status = gl.checkGL();
    if (!status || !complete) {
        release(gl.deleteTextures);
        if (!status) return status;
        return fail("Incomplete OpenGL post-processing framebuffer");
    }
    return {};
}

Status PostProcess::prepare(GLWindow& gl, const Host& host, std::span<const PostEffect> effects, int w, int h) {
    shaders.clear();
    if (effects.empty()) {
        release(gl.deleteTextures);
        return {};
    }
    if (auto s = gl.framebuffers.init(gl.profile); !s) return s;
    for (const auto& effect : effects) {
        if (!effect.program || effect.program->wordCount || effect.program->samplerCount)
            return fail("OpenGL post-processing expects only albedo and tint");
        auto linked = gl.programs.resolve(host, gl.profile, *effect.program);
        if (!linked) return std::unexpected(std::move(linked).error());
        shaders.push_back((*linked)->id);
    }
    return resize(gl, w, h, fb.blit && effects.size() > 1 ? 2 : 1);
}

void PostProcess::draw(GLWindow& gl, std::span<const PostEffect> effects) const {
    constexpr Vertex quads[]{
        {0,0,{},0,0}, {1,0,{},1,0}, {1,1,{},1,1}, {0,1,{},0,1},
        {0,0,{},0,1}, {1,0,{},1,1}, {1,1,{},1,0}, {0,1,{},0,0}
    };
    gl.bufferData(GL_ARRAY_BUFFER, sizeof(quads), quads, GL_STREAM_DRAW);
    gl.vertexAttrib3f(2, 2.f, -2.f, 0.f);
    gl.disableAttribute(1);
    gl.setBlend(MaterialBlend::Opaque);
    if (fb.blit) {
        fb.bind(GL_DRAW_FRAMEBUFFER, framebuffers[0]);
        fb.blit(0, 0, width, height, 0, height, width, 0, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    } else {
        gl.bindTexture(GL_TEXTURE_2D, textures[0]);
        fb.copy(GL_TEXTURE_2D, 0, 0, 0, 0, 0, width, height);
        constexpr float white[]{1,1,1,1};
        gl.vertexAttrib4fv(1, white);
        gl.drawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, nullptr);
    }
    for (std::size_t i = 0; i < effects.size(); ++i) {
        const bool last = i + 1 == effects.size();
        if (fb.blit) {
            fb.bind(GL_FRAMEBUFFER, last ? 0 : framebuffers[(i + 1) % 2]);
            gl.bindTexture(GL_TEXTURE_2D, textures[i % 2]);
        } else {
            fb.copy(GL_TEXTURE_2D, 0, 0, 0, 0, 0, width, height);
        }
        gl.clear(GL_COLOR_BUFFER_BIT);
        gl.programs.use(shaders[i]);
        gl.vertexAttrib4fv(1, effects[i].params.data());
        gl.drawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT,
                        last ? nullptr : reinterpret_cast<void*>(6 * sizeof(GLushort)));
    }
    gl.bindTexture(GL_TEXTURE_2D, 0);
    gl.enableAttribute(1);
    gl.programs.use(gl.program);
}

}

struct OpenGL::Impl {
    const Host& host;
    PresentMode lastMode = PresentMode::Fifo;
    std::unique_ptr<GLWindow> main;
    std::map<WindowId, GLWindow> extra;
    std::vector<Vertex> vertices;
    using TextureKey = std::pair<std::uint64_t, MaterialFilter>;
    struct Image { GLuint id; bool used; };
    std::map<TextureKey, Image> images;
    std::map<std::uint64_t, Geometry> geometry;
    std::map<std::uint64_t, Image> streams;
    std::vector<DrawRange> ranges;
    std::vector<GLuint> samplers;
    std::vector<TextureKey> last;
    std::vector<GLuint> selected;
    bool custom{};
    struct Draw {
        GLWindow* target;
        const WindowView* view;
        std::span<const Quad> quads;
    };
    std::vector<Draw> draws;

    Status prepareMaterials(GLWindow& window, std::span<const Quad> sorted, ShaderLimits limits) {
        ranges.clear();
        samplers.clear();
        custom = false;
        last.resize(limits.samplers + 1);
        selected.assign(last.size(), 0);
        bool uploaded = false;
        auto resolve = [&](std::size_t unit, const Asset<Texture>* asset, MaterialFilter filter) -> Status {
            if ((unit && !asset) || (asset && (!*asset || !asset->version())))
                return fail("Invalid OpenGL material texture");
            const TextureKey key{asset ? asset->version() : 0, asset ? filter : MaterialFilter::Nearest};
            if (!selected[unit] || key != last[unit]) {
                auto image = images.find(key);
                if (image == images.end()) {
                    auto id = window.upload(asset ? asset->get() : nullptr, key.second);
                    if (!id) return std::unexpected(std::move(id).error());
                    image = images.emplace(key, Image{*id, true}).first;
                    uploaded = true;
                }
                image->second.used = true;
                selected[unit] = image->second.id;
                last[unit] = key;
            }
            return {};
        };
        Status status;
        for (std::size_t i = 0; i < sorted.size(); ++i) {
            const auto& quad = sorted[i];
            const Geometry* mesh{};
            GLuint attributes{};
            if (quad.mesh) {
                const auto* model = quad.mesh->model;
                if (!model || !*model || !model->version()) {
                    status = fail("Invalid OpenGL mesh draw");
                    break;
                }
                auto found = geometry.find(model->version());
                if (found == geometry.end()) {
                    auto buffers = window.upload(**model);
                    if (!buffers) {
                        status = std::unexpected(std::move(buffers).error());
                        break;
                    }
                    found = geometry.emplace(model->version(), *buffers).first;
                    uploaded = true;
                }
                found->second.used = true;
                mesh = &found->second;
                if (const auto* stream = quad.mesh->stream) {
                    if (!stream->version || stream->widths.size() + 9 > limits.vertexAttributes ||
                        stream->data.size() > std::size_t(std::numeric_limits<GLsizeiptr>::max()) / sizeof(float)) {
                        status = fail("Invalid OpenGL vertex stream");
                        break;
                    }
                    auto [entry, inserted] = streams.try_emplace(stream->version);
                    auto& vbo = entry->second;
                    if (inserted) {
                        window.generateBuffers(1, &vbo.id);
                        window.bindBuffer(GL_ARRAY_BUFFER, vbo.id);
                        window.bufferData(GL_ARRAY_BUFFER, stream->data.size() * sizeof(float), stream->data.data(), GL_STATIC_DRAW);
                        window.bindBuffer(GL_ARRAY_BUFFER, window.vertexBuffer);
                        if (auto check = window.checkGL(); !check) {
                            window.deleteBuffers(1, &vbo.id);
                            streams.erase(entry);
                            status = std::move(check);
                            break;
                        }
                        uploaded = true;
                    }
                    attributes = vbo.id;
                    vbo.used = true;
                }
            }
            status = resolve(0, quad.texture, quad.filter);
            if (!status) break;
            if (const auto* shader = quad.shader) {
                custom = true;
                if (!shader->program || shader->program->samplerCount != shader->textures.size() ||
                    shader->program->wordCount != shader->words.size()) {
                    status = fail("Invalid OpenGL material bindings");
                    break;
                }
                if (shader->textures.size() > limits.samplers || shader->words.size() > limits.words) {
                    status = fail("OpenGL fragment shader exceeds device limits: " + shader->program->path);
                    break;
                }
                for (std::size_t j = 0; j < shader->program->samplerCount; ++j) {
                    status = resolve(j + 1, shader->textures[j], quad.filter);
                    if (!status) break;
                }
                if (!status) break;
            }
            auto extraUnits = std::span(selected).subspan(1, quad.shader ? quad.shader->textures.size() : 0);
            const auto same = [&](const DrawRange& previous) {
                if (previous.mesh || previous.blend != quad.blend || previous.albedo != selected[0]) return false;
                if (!quad.shader || !previous.shader) return previous.shader == quad.shader;
                return previous.shader->program->version == quad.shader->program->version &&
                       std::ranges::equal(std::span(samplers).subspan(previous.firstSampler), extraUnits) &&
                       std::ranges::equal(previous.shader->words, quad.shader->words);
            };
            if (mesh || ranges.empty() || sorted[i - 1].pass != quad.pass ||
                sorted[i - 1].overlayWindow != quad.overlayWindow ||
                sorted[i - 1].state != quad.state || !same(ranges.back())) {
                ranges.push_back({i + 1, samplers.size(), selected[0], quad.blend, quad.shader, mesh, attributes});
                if (!extraUnits.empty()) samplers.insert(samplers.end(), extraUnits.begin(), extraUnits.end());
            } else ranges.back().end = i + 1;
        }
        for (auto it = images.begin(); it != images.end();) {
            if (std::exchange(it->second.used, false)) ++it;
            else {
                window.deleteTextures(1, &it->second.id);
                it = images.erase(it);
            }
        }
        for (auto it = geometry.begin(); it != geometry.end();) {
            if (std::exchange(it->second.used, false)) ++it;
            else {
                window.deleteBuffers(2, it->second.buffers.data());
                it = geometry.erase(it);
            }
        }
        for (auto it = streams.begin(); it != streams.end();) {
            if (std::exchange(it->second.used, false)) ++it;
            else {
                window.deleteBuffers(1, &it->second.id);
                it = streams.erase(it);
            }
        }
        if (uploaded && !extra.empty()) window.finish();
        if (!status) return status;
        return window.checkGL();
    }

    explicit Impl(const Host& host) : host(host) {}
    ~Impl() {
        extra.clear();
        main.reset();
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
    }
};

OpenGL::OpenGL() = default;

Status OpenGL::open(const Host& host) {
    SDL_SetMainReady();
    if (auto status = require(SDL_InitSubSystem(SDL_INIT_VIDEO), "SDL_InitSubSystem"); !status)
        return status;
    auto state = std::make_unique<Impl>(host);
    const auto requested = host.graphics.backend;
    const bool automatic = requested == GraphicsBackend::Auto || requested == GraphicsBackend::OpenGL;
    std::string errors;
    for (const auto& profile : profiles) {
        if (!automatic && requested != profile.backend) continue;
        for (auto samples = host.msaaSamples; samples; samples /= 2) {
            for (int depth : {24, 16}) {
                auto candidate = std::make_unique<GLWindow>(profile, state->lastMode);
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
        result.samplers = std::min(result.samplers, target.limits.samplers);
        result.vertexAttributes = std::min(result.vertexAttributes, target.limits.vertexAttributes);
    }
    return result;
}
SDL_Window* OpenGL::mainWindow() const noexcept { return impl_->main->window; }

Result<SDL_Window*> OpenGL::addWindow(WindowId id, const char* title, std::uint32_t width, std::uint32_t height,
                                      PresentMode mode) {
    auto [it, inserted] = impl_->extra.try_emplace(id, impl_->main->profile, impl_->lastMode);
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
        if (impl_->main->activate()) {
            impl_->main->deleteBuffers(1, &it->second.vertexBuffer);
            it->second.post.release(impl_->main->deleteTextures, false);
            if (impl_->main->framebuffers.init(impl_->main->profile))
                it->second.targets.release(*impl_->main, false);
            it->second.programs.clear(impl_->main->programs.destroy);
        }
        impl_->extra.erase(it);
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

Status OpenGL::draw(std::span<const Quad> sorted, std::span<const WindowView> views) {
    auto& draws = impl_->draws;
    struct Frame {
        std::vector<Impl::Draw>& draws;
        std::vector<DrawRange>& ranges;
        ~Frame() {
            for (auto& draw : draws) draw.target->projected.clear();
            draws.clear();
            ranges.clear();
        }
    } frame{draws, impl_->ranges};
    bool project = false;
    for (const auto& view : views) {
        auto* target = impl_->main.get();
        if (view.window != target->window) {
            const auto it = impl_->extra.find(view.id);
            if (it == impl_->extra.end() || it->second.window != view.window) return fail("Unknown OpenGL window");
            target = &it->second;
        }
        if (SDL_GetWindowFlags(target->window) & SDL_WINDOW_MINIMIZED) {
            if (target->requestedInterval != swapInterval(view.presentMode)) {
                if (auto status = target->activate(); !status) return status;
                target->setPresentMode(view.presentMode);
            }
            continue;
        }
        draws.push_back({target, &view, sorted});
        project |= view.camera != Camera2D{};
    }
    if (project && !sorted.empty()) {
        const auto prepare = [&](std::size_t i) noexcept {
            auto& draw = draws[i];
            draw.quads = draw.view->project(sorted, draw.target->projected);
        };
        if (draws.size() == 1) prepare(0);
        else if (auto status = impl_->host.jobs.parallelFor(draws.size(), prepare, 1); !status) return status;
    }
    for (const auto& draw : draws) {
        if (auto status = draw.target->activate(); !status) return status;
        if (&draw == &draws.front()) {
            if (auto status = impl_->prepareMaterials(*draw.target, sorted, limits()); !status) return status;
        }
        if (auto status = draw.target->drawCurrent(impl_->host, draw.quads, impl_->ranges, impl_->samplers, impl_->vertices,
                                                   *draw.view, impl_->custom); !status)
            return status;
    }
    return {};
}

}
