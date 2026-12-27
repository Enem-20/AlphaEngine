#pragma once

#include "../RenderTypes.hpp"

#define SDL_MAIN_HANDLED
#define SDL_OPENGL_1_FUNCTION_TYPEDEFS
#include <SDL3/SDL_main.h>
#include <SDL3/SDL_opengl.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_video.h>
#include <bit>
#include <cstddef>
#include <cstring>
#include <map>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>

namespace Alpha::Engine::Render::GL {

inline Status require(bool ok, const char* operation) {
    if (!ok) return fail(std::string(operation) + ": " + SDL_GetError());
    return {};
}

template<class T>
Status load(T& function, const char* name) {
    function = reinterpret_cast<T>(SDL_GL_GetProcAddress(name));
    return require(function != nullptr, name);
}

template<class T, class... Args>
Result<std::invoke_result_t<T, Args...>> call(const char* name, Args... args) {
    T function{};
    if (auto status = load(function, name); !status)
        return std::unexpected(std::move(status).error());
    if constexpr (std::is_void_v<std::invoke_result_t<T, Args...>>) {
        function(args...);
        return {};
    } else {
        return function(args...);
    }
}

struct Profile {
    GraphicsBackend backend;
    int major, minor;
    bool core;
    const char* glsl;
};

constexpr auto vertexSource = R"(
    #if __VERSION__ >= 130
        in vec4 alphaVertex;
        in vec4 alphaColor;
        in vec4 alphaProjection;
        in vec4 alphaTexCoord;
        in vec3 alphaVertexNormal;
        in vec4 alphaRowX;
        in vec4 alphaRowY;
        in vec4 alphaRowW;
        in vec4 alphaRect;
        flat out vec4 alphaTint;
        out vec2 alphaUV;
        out vec3 alphaNormal;
        out vec3 alphaPosition;
    #else
        attribute vec3 alphaVertex;
        attribute vec4 alphaColor;
        attribute vec3 alphaProjection;
        attribute vec2 alphaTexCoord;
        attribute vec3 alphaVertexNormal;
        attribute vec4 alphaRowX;
        attribute vec4 alphaRowY;
        attribute vec4 alphaRowW;
        attribute vec4 alphaRect;
        varying vec4 alphaTint;
        varying vec2 alphaUV;
        varying vec3 alphaNormal;
        varying vec3 alphaPosition;
    #endif
    #if __VERSION__ >= 330
        vec2 sprite(out vec2 uv) {
            bool triangle = gl_VertexID >= 6;
            int id = triangle ? gl_VertexID - 6 : gl_VertexID;
            if (id == 0 || id == 5) {
                uv = alphaRect.xy;
                return alphaVertex.xy;
            }
            if (id == 1) {
                uv = triangle ? alphaRect.zw : vec2(alphaRect.x + alphaRect.z, alphaRect.y);
                return alphaVertex.zw;
            }
            if (id == 4) {
                uv = vec2(alphaRect.x, alphaRect.y + alphaRect.w);
                return alphaTexCoord.zw;
            }
            uv = triangle ? alphaTexCoord.zw : alphaRect.xy + alphaRect.zw;
            return alphaTexCoord.xy;
        }
    #endif
    void main() {
        alphaTint = alphaColor;
        if (alphaProjection.x == 0.0) {
            vec4 p = vec4(alphaVertex.xyz, 1.0);
            float w = dot(alphaRowW, p);
            gl_Position = vec4(dot(alphaRowX, p), -dot(alphaRowY, p), w - 0.1, w);
            alphaUV = alphaRect.xy + vec2(alphaTexCoord.x, 1.0 - alphaTexCoord.y) * alphaRect.zw;
            alphaNormal = alphaVertexNormal;
            alphaPosition = alphaVertex.xyz;
        } else {
            vec2 pos = alphaVertex.xy;
            alphaUV = alphaTexCoord.xy;
            #if __VERSION__ >= 330
                if (alphaProjection.w == 0.0) pos = sprite(alphaUV);
            #endif
            gl_Position = vec4(pos * alphaProjection.xy + vec2(-1.0, 1.0), 0.0, 1.0);
            alphaNormal = vec3(0.0, 0.0, 1.0);
            alphaPosition = vec3(alphaUV, 0.0);
        }
        if (alphaProjection.z < 0.0) gl_Position.y = -gl_Position.y;
    }
)";

constexpr auto fragmentPrefix = R"(
    uniform sampler2D albedo;
    #if __VERSION__ >= 130
        flat in vec4 alphaTint;
        in vec2 alphaUV;
        in vec3 alphaNormal;
        in vec3 alphaPosition;
        out vec4 alphaOutput;
        #define texture2D texture
    #else
        varying vec4 alphaTint;
        varying vec2 alphaUV;
        varying vec3 alphaNormal;
        varying vec3 alphaPosition;
    #endif
    #line 1
)";

constexpr auto fragmentSuffix = R"(
    void main() {
    #if __VERSION__ >= 130
        alphaOutput = shade(alphaUV, alphaTint);
    #else
        gl_FragColor = shade(alphaUV, alphaTint);
    #endif
    }
)";

constexpr auto defaultShader = "vec4 shade(vec2 uv, vec4 tint) { return tint * texture2D(albedo, uv); }";

template<class Deleter>
struct Pending {
    GLuint id;
    Deleter destroy;
    ~Pending() { if (id) destroy(id); }
};

inline Status attach(GLuint program, GLenum stage, const char* version, const char* source) {
    PFNGLDELETESHADERPROC release{};
    if (auto status = load(release, "glDeleteShader"); !status) return status;
    auto shader = call<PFNGLCREATESHADERPROC>("glCreateShader", stage);
    if (!shader) return std::unexpected(std::move(shader).error());
    if (!*shader) return fail("Cannot create OpenGL shader");
    Pending pending{*shader, release};
    const bool fragment = version && stage == GL_FRAGMENT_SHADER;
    const char* text[]{version ? version : "", fragment ? fragmentPrefix : "", source, fragment ? fragmentSuffix : ""};
    auto supplied = call<PFNGLSHADERSOURCEPROC>("glShaderSource", *shader, 4, text, nullptr);
    if (!supplied) return supplied;
    if (auto status = call<PFNGLCOMPILESHADERPROC>("glCompileShader", *shader); !status) return status;
    GLint compiled{};
    if (auto status = call<PFNGLGETSHADERIVPROC>("glGetShaderiv", *shader, GL_COMPILE_STATUS, &compiled); !status)
        return status;
    if (!compiled) {
        char log[1024]{};
        auto status = call<PFNGLGETSHADERINFOLOGPROC>("glGetShaderInfoLog", *shader,
                                                      GLsizei(sizeof(log)), nullptr, log);
        if (!status) return status;
        return fail(std::string("GLSL compilation failed: ") + log);
    }
    return call<PFNGLATTACHSHADERPROC>("glAttachShader", program, *shader);
}

inline Result<GLuint> createProgram(const Profile& profile, const ShaderProgram* shader = nullptr) {
    PFNGLDELETEPROGRAMPROC release{};
    if (auto status = load(release, "glDeleteProgram"); !status)
        return std::unexpected(std::move(status).error());
    auto program = call<PFNGLCREATEPROGRAMPROC>("glCreateProgram");
    if (!program) return std::unexpected(std::move(program).error());
    if (!*program) return fail("Cannot create OpenGL program");
    Pending pending{*program, release};
    using enum GraphicsBackend;
    const auto index = profile.backend == OpenGL21 ? 0 : profile.backend == OpenGL30 ? 1 :
                       profile.backend == OpenGL32 ? 2 : 3;
    const bool customVertex = shader && !shader->vertex.spirv.empty();
    const auto* vertex = customVertex ? shader->vertex.profiles[index].c_str() : vertexSource;
    if (auto status = attach(*program, GL_VERTEX_SHADER, customVertex ? nullptr : profile.glsl, vertex); !status)
        return std::unexpected(std::move(status).error());
    const char* source = shader ? shader->glsl.c_str() : defaultShader;
    auto version = profile.glsl;
    if (shader && !shader->profiles.front().empty()) {
        source = shader->profiles[index].c_str();
        version = nullptr;
    }
    if (auto status = attach(*program, GL_FRAGMENT_SHADER, version, source); !status)
        return std::unexpected(std::move(status).error());
    PFNGLBINDATTRIBLOCATIONPROC bind{};
    if (auto status = load(bind, "glBindAttribLocation"); !status)
        return std::unexpected(std::move(status).error());
    bind(*program, 0, "alphaVertex");
    bind(*program, 1, "alphaColor");
    bind(*program, 2, "alphaProjection");
    bind(*program, 3, "alphaTexCoord");
    bind(*program, 4, "alphaVertexNormal");
    bind(*program, 5, "alphaRowX");
    bind(*program, 6, "alphaRowY");
    bind(*program, 7, "alphaRowW");
    bind(*program, 8, "alphaRect");
    if (customVertex) {
        for (const auto& a : shader->attributes) {
            const auto name = "alphaExtra" + std::to_string(a.location - 3);
            bind(*program, a.location + 6, name.c_str());
        }
    }
    if (profile.major >= 3) {
        auto status = call<PFNGLBINDFRAGDATALOCATIONPROC>("glBindFragDataLocation", *program, 0, "alphaOutput");
        if (!status) return std::unexpected(std::move(status).error());
    }
    if (auto status = call<PFNGLLINKPROGRAMPROC>("glLinkProgram", *program); !status)
        return std::unexpected(std::move(status).error());
    GLint linked{};
    if (auto status = call<PFNGLGETPROGRAMIVPROC>("glGetProgramiv", *program, GL_LINK_STATUS, &linked); !status)
        return std::unexpected(std::move(status).error());
    if (!linked) {
        char log[1024]{};
        auto status = call<PFNGLGETPROGRAMINFOLOGPROC>("glGetProgramInfoLog", *program,
                                                       GLsizei(sizeof(log)), nullptr, log);
        if (!status) return std::unexpected(std::move(status).error());
        return fail(std::string("GLSL link failed: ") + log);
    }
    pending.id = 0;
    return program;
}

struct UniformLayout {
    GLenum type{};
    std::size_t words{};

    static UniformLayout from(const ShaderField& field, bool slang) {
        if (field.rows == 2) return {GL_FLOAT_MAT2, 8};
        if (field.rows == 3) return {GL_FLOAT_MAT3, 12};
        if (field.rows == 4) return {GL_FLOAT_MAT4, 16};
        if (field.rows != 1) return {};
        switch (field.kind) {
            case ShaderKind::Float:   return {GL_FLOAT, 1};
            case ShaderKind::Int:     return {GL_INT, 1};
            case ShaderKind::Bool:    return {slang ? GLenum(GL_INT) : GLenum(GL_BOOL), 1};
            case ShaderKind::Vec2:    return {GL_FLOAT_VEC2, 2};
            case ShaderKind::Vec3:    return {GL_FLOAT_VEC3, 3};
            case ShaderKind::Vec4:    return {GL_FLOAT_VEC4, 4};
            case ShaderKind::Sampler: return {GL_SAMPLER_2D, 0};
        }
        return {};
    }

    bool fits(const ShaderProgram& shader, const ShaderField& field, std::size_t size) const {
        if (type == GL_SAMPLER_2D) return size == 1 && field.index < shader.samplerCount;
        if (!words || words > shader.wordCount || field.index > shader.wordCount - words) return false;
        const auto available = shader.wordCount - words - field.index;
        return size == 1 || (field.stride >= words && field.stride <= available / (size - 1));
    }
};

struct Uniform {
    GLint location;
    GLsizei elements;
    std::size_t index, count, dimension;
    PFNGLUNIFORM1FVPROC send;
};

struct LinkedProgram {
    GLuint id{};
    std::vector<Uniform> uniforms;
    std::string path;
    std::vector<ShaderField> fields;
    std::vector<ShaderAttribute> attributes;
    bool customVertex{};
    std::string error;
    LinkedProgram* fallback{};
    bool used{};
    bool initialized{};
    std::vector<GLfloat> previous;
    std::size_t wordCount{}, samplerCount{};

    bool compatible(const ShaderProgram& next) const {
        if (!id || path != next.path || wordCount != next.wordCount ||
            samplerCount != next.samplerCount || attributes != next.attributes ||
            customVertex != !next.vertex.spirv.empty()) return false;
        return std::ranges::equal(fields, next.fields, [](const auto& a, const auto& b) {
            return a.name == b.name && a.index == b.index && a.kind == b.kind &&
                   a.rows == b.rows && a.count == b.count && a.stride == b.stride;
        });
    }
};

class Programs {
    GLuint builtin_{};
    std::vector<LinkedProgram*> bindings_;
    std::map<std::uint64_t, LinkedProgram> versions_;
    PFNGLUNIFORM1IPROC integer_{};
    std::array<PFNGLUNIFORM1FVPROC, 4> floats_{};
    std::array<PFNGLUNIFORMMATRIX2FVPROC, 3> matrices_{};

    Status link(const Profile& profile, const ShaderProgram& shader, LinkedProgram& output) {
        auto id = createProgram(profile, &shader);
        if (!id) return std::unexpected(std::move(id).error());
        Pending pending{*id, destroy};
        GLint count{}, length{};
        auto countStatus = call<PFNGLGETPROGRAMIVPROC>("glGetProgramiv", *id, GL_ACTIVE_UNIFORMS, &count);
        if (!countStatus) return countStatus;
        auto nameStatus = call<PFNGLGETPROGRAMIVPROC>("glGetProgramiv", *id, GL_ACTIVE_UNIFORM_MAX_LENGTH, &length);
        if (!nameStatus) return nameStatus;
        std::string name(static_cast<std::size_t>(length), '\0');
        std::vector<GLint> samplers(shader.samplerCount, -1);
        std::unordered_map<std::string_view, const ShaderField*> fields;
        fields.reserve(shader.fields.size());
        for (const auto& field : shader.fields) fields.emplace(field.name, &field);
        PFNGLGETACTIVEUNIFORMPROC activeUniform{};
        PFNGLGETUNIFORMLOCATIONPROC uniformLocation{};
        if (auto status = load(activeUniform, "glGetActiveUniform"); !status) return status;
        if (auto status = load(uniformLocation, "glGetUniformLocation"); !status) return status;
        std::size_t activeWords{};
        for (GLint i = 0; i < count; ++i) {
            GLenum type{};
            GLint size{};
            activeUniform(*id, i, length, nullptr, &size, &type, name.data());
            std::string_view key(name.c_str());
            if (key == "albedo" && type == GL_SAMPLER_2D) continue;
            const bool slang = !shader.profiles.front().empty();
            const bool array = key.ends_with("[0]");
            if (array) {
                key.remove_suffix(3);
                if (key.ends_with(".data")) key.remove_suffix(5);
            }
            if (slang && key.contains('.')) key.remove_prefix(key.rfind('.') + 1);
            auto found = fields.find(key);
            if (found == fields.end() || size <= 0 || std::size_t(size) > found->second->count ||
                (size > 1 && !array))
                return fail("Unexpected uniform " + std::string(key));
            const auto* field = found->second;
            const auto layout = UniformLayout::from(*field, slang);
            if (type != layout.type || !layout.fits(shader, *field, size))
                return fail("Invalid uniform layout for " + field->name);
            if (type == GL_SAMPLER_2D) {
                auto& slot = samplers[field->index];
                slot = uniformLocation(*id, name.c_str());
                if (slot < 0) return fail("Missing uniform " + field->name);
                continue;
            }
            const auto send = type == GL_INT || type == GL_BOOL || field->rows > 1 ? nullptr : floats_[layout.words - 1];
            const GLsizei elements = send && field->stride == layout.words ? size : 1;
            for (GLint item = 0; item < size; item += elements) {
                std::string element = name.c_str();
                if (item) element.replace(element.size() - 3, 3, "[" + std::to_string(item) + "]");
                const auto location = uniformLocation(*id, element.c_str());
                if (location < 0) return fail("Missing uniform " + field->name);
                const auto countWords = layout.words * elements;
                output.uniforms.push_back({location, elements, field->index + item * field->stride,
                                           countWords, field->rows, send});
                activeWords += countWords;
            }
        }
        if (shader.samplerCount) {
            use(*id);
            for (std::size_t slot = 0; slot < shader.samplerCount; ++slot) {
                if (samplers[slot] != -1) integer_(samplers[slot], static_cast<GLint>(slot + 1));
            }
            use(builtin_);
        }
        output.fields = shader.fields;
        output.attributes = shader.attributes;
        output.customVertex = !shader.vertex.spirv.empty();
        output.previous.resize(activeWords);
        output.wordCount = shader.wordCount;
        output.samplerCount = shader.samplerCount;
        output.path = shader.path;
        output.id = std::exchange(pending.id, 0u);
        return {};
    }

public:
    PFNGLUSEPROGRAMPROC use{};
    PFNGLDELETEPROGRAMPROC destroy{};

    Status init(GLuint builtin) {
        builtin_ = builtin;
        if (auto status = load(use, "glUseProgram"); !status) return status;
        if (auto status = load(destroy, "glDeleteProgram"); !status) return status;
        if (auto status = load(integer_, "glUniform1i"); !status) return status;
        if (auto status = load(floats_[0], "glUniform1fv"); !status) return status;
        if (auto status = load(floats_[1], "glUniform2fv"); !status) return status;
        if (auto status = load(floats_[2], "glUniform3fv"); !status) return status;
        if (auto status = load(floats_[3], "glUniform4fv"); !status) return status;
        if (auto status = load(matrices_[0], "glUniformMatrix2fv"); !status) return status;
        if (auto status = load(matrices_[1], "glUniformMatrix3fv"); !status) return status;
        return load(matrices_[2], "glUniformMatrix4fv");
    }

    Result<LinkedProgram*> resolve(const Host& host, const Profile& profile, const ShaderProgram& shader) {
        auto [it, added] = versions_.try_emplace(shader.version);
        auto& entry = it->second;
        entry.used = true;
        if (added) {
            if (auto status = link(profile, shader, entry); !status) {
                entry.error = shader.path + ": " + status.error();
                for (auto j = versions_.rbegin(); j != versions_.rend(); ++j) {
                    if (!j->second.compatible(shader)) continue;
                    entry.fallback = &j->second;
                    if (host.log) host.log(host.context, entry.error.c_str());
                    break;
                }
            }
        }
        auto* linked = entry.id ? &entry : entry.fallback;
        if (!linked) return fail(entry.error);
        if (linked->wordCount != shader.wordCount || linked->samplerCount != shader.samplerCount)
            return fail("OpenGL shader layout changed without a version update");
        linked->used = true;
        return linked;
    }

    Status bind(const Host& host, const Profile& profile, std::span<const ShaderProgram* const> programs) {
        bindings_.clear();
        bindings_.reserve(programs.size());
        for (const auto* shader : programs) {
            auto linked = resolve(host, profile, *shader);
            if (!linked) return std::unexpected(std::move(linked).error());
            bindings_.push_back(*linked);
        }
        return {};
    }

    LinkedProgram* binding(std::size_t slot) const { return bindings_[slot]; }

    void collect() {
        for (auto it = versions_.begin(); it != versions_.end();) {
            if (std::exchange(it->second.used, false)) ++it;
            else {
                if (it->second.id) destroy(it->second.id);
                it = versions_.erase(it);
            }
        }
    }

    void clear(PFNGLDELETEPROGRAMPROC release) {
        bindings_.clear();
        for (auto& [_, entry] : versions_) if (entry.id) release(entry.id);
        versions_.clear();
    }

    void upload(LinkedProgram& linked, const ShaderDraw& draw) const {
        static_assert(sizeof(GLfloat) == sizeof(std::uint32_t));
        auto cursor = linked.previous.data();
        for (const auto& [location, elements, index, count, dimension, send] : linked.uniforms) {
            auto* data = cursor;
            cursor += count;
            const auto bytes = count * sizeof(GLfloat);
            if (linked.initialized && !std::memcmp(data, draw.words.data() + index, bytes)) continue;
            std::memcpy(data, draw.words.data() + index, bytes);
            if (dimension > 1) {
                GLfloat values[16];
                for (std::size_t row = 0; row < dimension; ++row)
                    std::memcpy(values + row * dimension, data + row * 4,
                                dimension * sizeof(GLfloat));
                matrices_[dimension - 2](location, 1, GL_FALSE, values);
            } else if (send) send(location, elements, data);
            else integer_(location, std::bit_cast<GLint>(draw.words[index]));
        }
        linked.initialized = true;
    }
};

}
