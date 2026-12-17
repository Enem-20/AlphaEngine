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
        in vec3 alphaVertex;
        in vec4 alphaColor;
        in vec3 alphaProjection;
        in vec2 alphaTexCoord;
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
    void main() {
        alphaTint = alphaColor;
        if (alphaProjection.x == 0.0) {
            vec4 p = vec4(alphaVertex, 1.0);
            float w = dot(alphaRowW, p);
            gl_Position = vec4(dot(alphaRowX, p), -dot(alphaRowY, p), w - 0.1, w);
            alphaUV = alphaRect.xy + vec2(alphaTexCoord.x, 1.0 - alphaTexCoord.y) * alphaRect.zw;
            alphaNormal = alphaVertexNormal;
            alphaPosition = alphaVertex;
        } else {
            gl_Position = vec4(alphaVertex.xy * alphaProjection.xy + vec2(-1.0, 1.0), 0.0, 1.0);
            alphaUV = alphaTexCoord;
            alphaNormal = vec3(0.0, 0.0, 1.0);
            alphaPosition = vec3(alphaTexCoord, 0.0);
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

struct Uniform {
    GLint location;
    std::size_t index, count;
    std::size_t dimension{};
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
    std::vector<std::uint32_t> previous;
    std::size_t samplerCount{};

    bool compatible(const ShaderProgram& next) const {
        if (!id || path != next.path || previous.size() != next.wordCount ||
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
            GLenum expected{};
            std::size_t words = 1;
            switch (field->kind) {
                case ShaderKind::Float:   expected = GL_FLOAT; break;
                case ShaderKind::Int:     expected = GL_INT; break;
                case ShaderKind::Bool:    expected = slang ? GL_INT : GL_BOOL; break;
                case ShaderKind::Vec2:    expected = GL_FLOAT_VEC2; words = 2; break;
                case ShaderKind::Vec3:    expected = GL_FLOAT_VEC3; words = 3; break;
                case ShaderKind::Vec4:    expected = GL_FLOAT_VEC4; words = 4; break;
                case ShaderKind::Sampler: expected = GL_SAMPLER_2D; break;
            }
            const auto dimension = field->rows;
            if (dimension > 1) {
                expected = dimension == 2 ? GL_FLOAT_MAT2 : dimension == 3 ? GL_FLOAT_MAT3 : GL_FLOAT_MAT4;
                words = dimension * 4;
            }
            if (type != expected || (field->kind == ShaderKind::Sampler
                ? field->index >= shader.samplerCount
                : words > shader.wordCount || field->index + (size - 1) * field->stride > shader.wordCount - words))
                return fail("Invalid uniform layout for " + field->name);
            for (GLint item = 0; item < size; ++item) {
                std::string element = name.c_str();
                if (item) element.replace(element.size() - 3, 3, "[" + std::to_string(item) + "]");
                const auto location = uniformLocation(*id, element.c_str());
                if (location < 0) return fail("Missing uniform " + field->name);
                if (type == GL_SAMPLER_2D) samplers[field->index] = location;
                else {
                    auto send = type == GL_INT || type == GL_BOOL || dimension > 1 ? nullptr : floats_[words - 1];
                    output.uniforms.push_back({location, field->index + item * field->stride, words, dimension, send});
                }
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
        output.previous.resize(shader.wordCount);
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
        if (linked->previous.size() != shader.wordCount || linked->samplerCount != shader.samplerCount)
            return fail("OpenGL shader layout changed without a version update");
        linked->used = true;
        return linked;
    }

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
        for (auto& [_, entry] : versions_) if (entry.id) release(entry.id);
        versions_.clear();
    }

    void upload(LinkedProgram& linked, const ShaderDraw& draw) const {
        if (linked.initialized && std::ranges::equal(linked.previous, draw.words)) return;
        for (const auto& [location, index, count, dimension, send] : linked.uniforms) {
            if (linked.initialized && !std::memcmp(linked.previous.data() + index, draw.words.data() + index,
                                                    count * sizeof(std::uint32_t))) continue;
            if (dimension > 1) {
                GLfloat values[16];
                for (std::size_t row = 0; row < dimension; ++row)
                    std::memcpy(values + row * dimension, draw.words.data() + index + row * 4,
                                dimension * sizeof(GLfloat));
                matrices_[dimension - 2](location, 1, GL_FALSE, values);
            } else if (send) {
                GLfloat values[4];
                std::memcpy(values, draw.words.data() + index, count * sizeof(GLfloat));
                send(location, 1, values);
            } else integer_(location, std::bit_cast<GLint>(draw.words[index]));
        }
        linked.initialized = true;
        std::ranges::copy(draw.words, linked.previous.begin());
    }
};

}
