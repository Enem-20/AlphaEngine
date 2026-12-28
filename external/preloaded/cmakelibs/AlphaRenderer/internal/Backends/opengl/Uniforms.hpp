#pragma once

#include "GLApi.hpp"
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <vector>

namespace Alpha::Engine::Render::GL {

struct Uniform {
    GLint location;
    GLsizei elements;
    std::size_t index, count, dimension;
    PFNGLUNIFORM1FVPROC send;
};

struct UniformValues {
    std::vector<Uniform> uniforms;
    std::vector<GLfloat> previous;
    bool initialized{};
};

class UniformUploader {
    PFNGLUNIFORM1IPROC integer_{};
    std::array<PFNGLUNIFORM1FVPROC, 4> floats_{};
    std::array<PFNGLUNIFORMMATRIX2FVPROC, 3> matrices_{};

public:
    Status init() {
        if (auto status = load(integer_, "glUniform1i"); !status) return status;
        if (auto status = load(floats_[0], "glUniform1fv"); !status) return status;
        if (auto status = load(floats_[1], "glUniform2fv"); !status) return status;
        if (auto status = load(floats_[2], "glUniform3fv"); !status) return status;
        if (auto status = load(floats_[3], "glUniform4fv"); !status) return status;
        if (auto status = load(matrices_[0], "glUniformMatrix2fv"); !status) return status;
        if (auto status = load(matrices_[1], "glUniformMatrix3fv"); !status) return status;
        return load(matrices_[2], "glUniformMatrix4fv");
    }

    PFNGLUNIFORM1FVPROC floatSetter(std::size_t components) const { return floats_[components - 1]; }

    void bindSamplers(PFNGLUSEPROGRAMPROC use, GLuint id, GLuint builtin, std::span<const GLint> samplers) const {
        if (samplers.empty()) return;
        use(id);
        for (std::size_t slot = 0; slot < samplers.size(); ++slot)
            if (samplers[slot] != -1) integer_(samplers[slot], static_cast<GLint>(slot + 1));
        use(builtin);
    }

    void upload(UniformValues& state, std::span<const std::uint32_t> words) const {
        static_assert(sizeof(GLfloat) == sizeof(std::uint32_t));
        auto cursor = state.previous.data();
        for (const auto& [location, elements, index, count, dimension, send] : state.uniforms) {
            auto* data = cursor;
            cursor += count;
            const auto bytes = count * sizeof(GLfloat);
            if (state.initialized && !std::memcmp(data, words.data() + index, bytes)) continue;
            std::memcpy(data, words.data() + index, bytes);
            if (dimension > 1) {
                GLfloat values[16];
                for (std::size_t row = 0; row < dimension; ++row)
                    std::memcpy(values + row * dimension, data + row * 4,
                                dimension * sizeof(GLfloat));
                matrices_[dimension - 2](location, 1, GL_FALSE, values);
            } else if (send) send(location, elements, data);
            else integer_(location, std::bit_cast<GLint>(words[index]));
        }
        state.initialized = true;
    }
};

}
