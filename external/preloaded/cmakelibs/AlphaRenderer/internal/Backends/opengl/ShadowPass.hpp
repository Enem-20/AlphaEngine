#pragma once

#include "DrawList.hpp"
#include "ProgramBuilder.hpp"
#include <Alpha/Contracts/GpuProfile.hpp>
#include <map>

namespace Alpha::Engine::Render::GL {

class ShadowPass {
    struct Atlas {
        GLuint texture{}, framebuffer{};
        unsigned side{}, columns{}, rows{};
        std::vector<std::uint64_t> versions;

        void drop(const auto& gl) {
            if (framebuffer) gl.framebuffers.destroy(1, &framebuffer);
            if (texture) gl.deleteTextures(1, &texture);
            *this = {};
        }
    };

    std::map<std::uint64_t, Atlas> atlases_;
    std::vector<GLuint> bindings_;
    GLuint programs_[2][2]{};
    GLint palettes_[2]{};
    PFNGLUNIFORM4FVPROC upload_{};
    PFNGLSCISSORPROC scissor_{};
    PFNGLDRAWBUFFERPROC drawBuffer_{};
    PFNGLREADBUFFERPROC readBuffer_{};

    Status init(auto& gl, bool masked, bool skin=false) {
        auto& program = programs_[skin][masked];
        if (program) return {};
        if (gl.profile.backend != GraphicsBackend::OpenGL33) return fail("Shadows require OpenGL 3.3");
        if (auto s = gl.framebuffers.init(gl.profile); !s) return s;
        if (auto s = load(scissor_, "glScissor"); !s) return s;
        if (auto s = load(drawBuffer_, "glDrawBuffer"); !s) return s;
        if (auto s = load(readBuffer_, "glReadBuffer"); !s) return s;
        if (auto s = call<PFNGLCLEARDEPTHPROC>("glClearDepth", 1.0); !s) return s;

        // The near plane clips at w = 0.0001. Interpolating light-space depth
        // separately keeps the sampled value linear for both projection types.
        constexpr auto vertex = R"(
            in vec3 alphaVertex;
            in vec4 alphaRowX, alphaRowY, alphaRowW;
            layout(location = 8) in vec4 rowDepth;
            out float depth;
            #ifdef ALPHA_CUTOUT
                in vec2 alphaTexCoord;
                layout(location = 1) in vec4 uvRect;
                layout(location = 2) in vec2 maskParams;
                flat out vec2 alpha;
                out vec2 uv;
            #endif
            void main() {
                #ifdef ALPHA_DEPTH_SKIN
                vec3 n = vec3(0);
                vec4 p = vec4(skinVertex(alphaVertex,n),1.0);
                #else
                vec4 p = vec4(alphaVertex, 1.0);
                #endif
                float w = dot(alphaRowW, p);
                gl_Position = vec4(dot(alphaRowX, p), dot(alphaRowY, p), w - 0.0002, w);
                depth = dot(rowDepth, p);
                #ifdef ALPHA_CUTOUT
                    uv = uvRect.xy + vec2(alphaTexCoord.x, 1.0 - alphaTexCoord.y) * uvRect.zw;
                    alpha = maskParams;
                #endif
            }
        )";
        constexpr auto fragment = R"(
            in float depth;
            #ifdef ALPHA_CUTOUT
                uniform sampler2D albedo;
                flat in vec2 alpha;
                in vec2 uv;
            #endif
            void main() {
                #ifdef ALPHA_CUTOUT
                    if (texture(albedo, uv).a * alpha.x < alpha.y) discard;
                #endif
                if (depth < 0.0 || depth >= 1.0) discard;
                gl_FragDepth = depth;
            }
        )";
        std::string prefix = "#version 330 core\n";
        if (masked) prefix += "#define ALPHA_CUTOUT 1\n";
        auto vs=prefix;
        if (skin) {
            if (auto status=load(upload_,"glUniform4fv"); !status) return status;
            vs+="#define ALPHA_DEPTH_SKIN\n"+skinSource(std::min<std::size_t>(768,gl.limits.vertexWords/4));
        }
        auto linked = buildProgram(gl.profile, {(vs + vertex).c_str()}, {(prefix + fragment).c_str()});
        if (!linked) return std::unexpected(std::move(linked).error());
        if (skin) {
            auto location=call<PFNGLGETUNIFORMLOCATIONPROC>("glGetUniformLocation",*linked,"skinRows[0]");
            if (!location || *location<0) {
                gl.programs.destroy(*linked);
                return fail("Missing OpenGL shadow palette");
            }
            palettes_[masked]=*location;
        }
        program = *linked;
        return {};
    }

    Status configure(const auto& gl, Atlas& atlas, const ShadowPlan& plan) {
        const auto side = plan.side, columns = plan.columns, rows = plan.rows;
        if (!columns || !rows || !side || side > unsigned(gl.maxTextureSize) / std::max(columns, rows) ||
            plan.tiles.empty() || plan.tiles.size() > std::uint64_t{columns} * rows)
            return fail("Invalid OpenGL shadow atlas size");
        if (atlas.side == side && atlas.columns == columns && atlas.rows == rows) return {};
        atlas.drop(gl);
        const auto& fb = gl.framebuffers;
        gl.genTextures(1, &atlas.texture);
        fb.generate(1, &atlas.framebuffer);
        if (!atlas.texture || !atlas.framebuffer) {
            atlas.drop(gl);
            if (auto status = gl.checkGL(); !status) return status;
            return fail("Cannot allocate OpenGL shadow atlas");
        }
        gl.bindTexture(GL_TEXTURE_2D, atlas.texture);
        gl.texImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, side * columns, side * rows,
                      0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr);
        gl.texParameter(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        gl.texParameter(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        gl.texParameter(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        gl.texParameter(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        gl.bindTexture(GL_TEXTURE_2D, 0);

        fb.bind(GL_FRAMEBUFFER, atlas.framebuffer);
        fb.attach(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, atlas.texture, 0);
        drawBuffer_(GL_NONE);
        readBuffer_(GL_NONE);
        const auto complete = fb.check(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        fb.bind(GL_FRAMEBUFFER, fb.screen);
        auto status = gl.checkGL();
        if (!status || !complete) {
            atlas.drop(gl);
            if (!status) return status;
            return fail("Incomplete OpenGL shadow framebuffer");
        }
        atlas.side = side;
        atlas.columns = columns;
        atlas.rows = rows;
        return {};
    }

    Status render(auto& gl, Atlas& atlas, const ShadowPlan& plan, std::span<const Geometry* const> models,
                  std::span<const GLuint> masks, std::span<const GLuint> skins) {
        auto& versions = atlas.versions;
        versions.resize(plan.tiles.size());
        if (std::ranges::equal(versions, plan.tiles, {}, {}, &ShadowTile::version)) return {};
        gl.timer.pass(GpuPass::Shadow);
        const auto& fb = gl.framebuffers;
        fb.bind(GL_FRAMEBUFFER, atlas.framebuffer);
        gl.programs.use(programs_[0][0]);
        gl.enable(GL_SCISSOR_TEST);
        gl.enable(GL_DEPTH_TEST);
        gl.depthFunc(GL_LESS);
        gl.disableAttribute(1);
        const Geometry* current{};
        GLuint texture{};
        bool masked{},skinned{};
        GLuint attributes{};
        unsigned palette[2]{};
        for (std::size_t i = 0; i < plan.tiles.size(); ++i) {
            const auto& tile = plan.tiles[i];
            if (versions[i] == tile.version) continue;
            const GLint x = (i % plan.columns) * plan.side, y = (i / plan.columns) * plan.side;
            gl.viewport(x, y, plan.side, plan.side);
            scissor_(x, y, plan.side, plan.side);
            gl.clear(GL_DEPTH_BUFFER_BIT);
            for (const auto& draw : tile.draws) {
                const auto* mesh = models[draw.modelIndex];
                if (current != mesh) {
                    current = mesh;
                    gl.bindMesh(*mesh);
                }
                if (masked != bool(draw.mask) || skinned != bool(draw.skin)) {
                    masked = draw.mask != 0;
                    skinned = draw.skin != 0;
                    gl.programs.use(programs_[skinned][masked]);
                }
                if (draw.skin) {
                    const auto buffer=skins[draw.skin-1];
                    if (attributes!=buffer) {
                        if (!attributes) {
                            gl.enableAttribute(9);
                            gl.enableAttribute(10);
                        }
                        gl.bindBuffer(GL_ARRAY_BUFFER,attributes=buffer);
                        gl.pointer(9,4,GL_FLOAT,GL_FALSE,8*sizeof(GLfloat),nullptr);
                        gl.pointer(10,4,GL_FLOAT,GL_FALSE,8*sizeof(GLfloat),reinterpret_cast<void*>(4*sizeof(GLfloat)));
                    }
                    if (palette[masked]!=draw.skin) {
                        const auto& rows=plan.skins[draw.skin-1].rows;
                        upload_(palettes_[masked],GLsizei(rows.size()/4),rows.data());
                        palette[masked]=draw.skin;
                    }
                }
                if (draw.mask) {
                    const auto& mask = plan.masks[draw.mask - 1];
                    const auto image = masks[draw.mask - 1];
                    if (texture != image) gl.bindTexture(GL_TEXTURE_2D, texture = image);
                    const GLfloat params[]{mask.alpha[0], mask.alpha[1], 0, 0};
                    gl.vertexAttrib4fv(1, mask.uv.data());
                    gl.vertexAttrib4fv(2, params);
                }
                gl.vertexAttrib4fv(5, draw.rowX.data());
                gl.vertexAttrib4fv(6, draw.rowY.data());
                gl.vertexAttrib4fv(7, draw.rowW.data());
                gl.vertexAttrib4fv(8, draw.rowDepth.data());
                gl.drawElements(GL_TRIANGLES, mesh->indexCount, GL_UNSIGNED_INT, nullptr);
            }
            versions[i] = tile.version;
        }
        if (texture) gl.bindTexture(GL_TEXTURE_2D, 0);
        if (attributes) {
            gl.disableAttribute(9);
            gl.disableAttribute(10);
            gl.bindBuffer(GL_ARRAY_BUFFER,gl.vertexBuffer);
            gl.pointer(9,1,GL_FLOAT,GL_FALSE,sizeof(Vertex),nullptr);
            gl.pointer(10,1,GL_FLOAT,GL_FALSE,sizeof(Vertex),nullptr);
        }
        gl.bindQuads();
        gl.disable(GL_SCISSOR_TEST);
        gl.disable(GL_DEPTH_TEST);
        gl.depthFunc(GL_LEQUAL);
        gl.programs.use(gl.program);
        fb.bind(GL_FRAMEBUFFER, fb.screen);
        auto status = gl.checkGL();
        if (!status) versions.clear();
        return status;
    }

public:
    std::span<const GLuint> bindings() const { return bindings_; }

    std::uint64_t bytes() const noexcept {
        std::uint64_t result{};
        for (const auto& [_, a] : atlases_) result += std::uint64_t{a.side} * a.side * a.columns * a.rows * 4;
        return result;
    }

    void retire(auto& pending) {
        for (const auto& [_, a] : atlases_) if (a.texture) pending.deleteTextures(1, &a.texture);
        atlases_.clear();
        for (auto& pair:programs_) for (auto& program:pair)
            if (program) pending.program(std::exchange(program,0u));
    }

    void release(const auto& gl) {
        for (auto& [_, a] : atlases_) a.drop(gl);
        atlases_.clear();
        for (auto& pair:programs_) for (auto& program:pair)
            if (program) gl.programs.destroy(std::exchange(program,0u));
    }

    Status draw(auto& gl, const DrawList& list) {
        bindings_.clear();
        const auto plans = list.shadows();
        std::erase_if(atlases_, [&](auto& pair) {
            if (std::ranges::contains(plans, pair.first, &ShadowPlan::id)) return false;
            pair.second.drop(gl);
            return true;
        });
        if (plans.empty()) return {};
        if (auto status = init(gl, false); !status) return status;
        auto casters = list.casters();
        auto masks = list.masks();
        auto skins = list.skins();
        if (!masks.empty()) {
            if (auto status = init(gl, true); !status) return status;
        }
        if (!skins.empty()) {
            if (auto status = init(gl,false,true); !status) return status;
            if (!masks.empty()) {
                if (auto status = init(gl,true,true); !status) return status;
            }
        }
        for (const auto* plan : plans) {
            auto& atlas = atlases_[plan->id];
            if (auto status = configure(gl, atlas, *plan); !status) return status;
            if (auto status = render(gl, atlas, *plan, casters.first(plan->models.size()), masks, skins); !status) return status;
            casters = casters.subspan(plan->models.size());
            masks = masks.subspan(plan->masks.size());
            skins = skins.subspan(plan->skins.size());
            bindings_.push_back(atlas.texture);
        }
        return {};
    }
};

}
