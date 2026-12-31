#pragma once

#include "../Shader.hpp"
#include "GLApi.hpp"

namespace Alpha::Engine::Render::GL {

inline std::string skinSource(std::size_t rows) {
    static constexpr unsigned char code[] = {
#embed "../MeshSkin.glsl"
        , 0
    };
    return "#define ALPHA_SKIN_ROWS "+std::to_string(rows)+"\n"+reinterpret_cast<const char*>(code);
}

constexpr unsigned char meshLightingSource[] = {
#embed "../MeshIrradiance.glsl"
    , 0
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
        #ifdef ALPHA_MESH_LIGHTING
            in vec4 alphaLightXY;
            in vec4 alphaLightZ;
            out vec4 alphaTint;
        #else
            flat out vec4 alphaTint;
        #endif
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
            #ifdef ALPHA_SKIN_ROWS
                vec3 n = alphaVertexNormal;
                vec4 p = vec4(skinVertex(alphaVertex.xyz,n),1.0);
                alphaNormal = n;
            #else
            vec4 p = vec4(alphaVertex.xyz, 1.0);
                alphaNormal = alphaVertexNormal;
            #endif
            float w = dot(alphaRowW, p);
            gl_Position = vec4(dot(alphaRowX, p), -dot(alphaRowY, p), w - 0.1, w);
            alphaUV = alphaRect.xy + vec2(alphaTexCoord.x, 1.0 - alphaTexCoord.y) * alphaRect.zw;
            #ifdef ALPHA_MESH_LIGHTING
                alphaTint.rgb = meshIrradiance(alphaVertexNormal, alphaLightXY, alphaLightZ, alphaColor.rgb);
            #endif
            alphaPosition = p.xyz;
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
        #ifdef ALPHA_MESH_LIGHTING
            in vec4 alphaTint;
        #else
            flat in vec4 alphaTint;
        #endif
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

inline Status attach(GLuint program, GLenum stage, const char* version, const char* source, bool lighting = false) {
    PFNGLDELETESHADERPROC release{};
    if (auto status = load(release, "glDeleteShader"); !status) return status;
    auto shader = call<PFNGLCREATESHADERPROC>("glCreateShader", stage);
    if (!shader) return std::unexpected(std::move(shader).error());
    if (!*shader) return fail("Cannot create OpenGL shader");
    Pending pending{*shader, release};
    const bool fragment = version && stage == GL_FRAGMENT_SHADER;
    const char* text[]{version ? version : "", lighting ? "\n#define ALPHA_MESH_LIGHTING\n" : "",
        lighting && !fragment ? reinterpret_cast<const char*>(meshLightingSource) : "",
        fragment ? fragmentPrefix : "", source, fragment ? fragmentSuffix : ""};
    auto supplied = call<PFNGLSHADERSOURCEPROC>("glShaderSource", *shader, GLsizei(std::size(text)), text, nullptr);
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

struct StageSource {
    const char* source;
    const char* version{}; // Null for a complete GLSL stage with its own #version.
};

inline Result<GLuint> buildProgram(const Profile& profile, StageSource vertex, StageSource fragment,
                                  bool lighting = false, std::span<const ShaderAttribute> attributes = {}) {
    PFNGLDELETEPROGRAMPROC release{};
    if (auto status = load(release, "glDeleteProgram"); !status)
        return std::unexpected(std::move(status).error());
    auto program = call<PFNGLCREATEPROGRAMPROC>("glCreateProgram");
    if (!program) return std::unexpected(std::move(program).error());
    if (!*program) return fail("Cannot create OpenGL program");
    Pending pending{*program, release};
    if (auto status = attach(*program, GL_VERTEX_SHADER, vertex.version, vertex.source, lighting); !status)
        return std::unexpected(std::move(status).error());
    if (auto status = attach(*program, GL_FRAGMENT_SHADER, fragment.version, fragment.source, lighting); !status)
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
    if (lighting) {
        bind(*program, 9, "alphaLightXY");
        bind(*program, 10, "alphaLightZ");
    } else {
        for (const auto& a : attributes) {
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

inline Result<GLuint> createProgram(const Profile& profile, const ShaderProgram* shader = nullptr, bool lighting = false) {
    using enum GraphicsBackend;
    const auto index = profile.backend == OpenGL21 ? 0 : profile.backend == OpenGL30 ? 1 :
                       profile.backend == OpenGL32 ? 2 : 3;
    StageSource vertex{vertexSource, profile.glsl};
    StageSource fragment{shader ? shader->glsl.c_str() : defaultShader, profile.glsl};
    std::span<const ShaderAttribute> attributes;
    std::string skin;
    if (shader && shader->lighting && !shader->attributes.empty()) {
        if (profile.backend!=OpenGL33) return fail("Skinned PBR needs OpenGL 3.3");
        skin = skinSource(shader->fields.back().count) + vertexSource;
        vertex = {skin.c_str(), profile.glsl};
    } else if (shader && !shader->vertex.spirv.empty()) {
        vertex = {shader->vertex.profiles[index].c_str()};
        attributes = shader->attributes;
    }
    if (shader && !shader->profiles.front().empty()) fragment = {shader->profiles[index].c_str()};
    return buildProgram(profile, vertex, fragment, lighting, attributes);
}

}
