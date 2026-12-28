#pragma once

#include "../Shader.hpp"
#include "Uniforms.hpp"
#include <string_view>
#include <unordered_map>

namespace Alpha::Engine::Render::GL {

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
        if (!size) return false;
        if (type == GL_SAMPLER_2D) return size == 1 && field.index < shader.samplerCount;
        if (!words || words > shader.wordCount || field.index > shader.wordCount - words) return false;
        const auto available = shader.wordCount - words - field.index;
        return size == 1 || (field.stride >= words && field.stride <= available / (size - 1));
    }
};

struct ProgramReflection {
    UniformValues values;
    std::vector<GLint> samplers;

    Status read(GLuint id, const ShaderProgram& shader, const UniformUploader& uploader) {
        GLint count{}, length{};
        auto countStatus = call<PFNGLGETPROGRAMIVPROC>("glGetProgramiv", id, GL_ACTIVE_UNIFORMS, &count);
        if (!countStatus) return countStatus;
        auto nameStatus = call<PFNGLGETPROGRAMIVPROC>("glGetProgramiv", id, GL_ACTIVE_UNIFORM_MAX_LENGTH, &length);
        if (!nameStatus) return nameStatus;
        std::string name(static_cast<std::size_t>(length), '\0');
        samplers.assign(shader.samplerCount, -1);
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
            activeUniform(id, i, length, nullptr, &size, &type, name.data());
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
                slot = uniformLocation(id, name.c_str());
                if (slot < 0) return fail("Missing uniform " + field->name);
                continue;
            }
            const auto send = type == GL_INT || type == GL_BOOL || field->rows > 1 ? nullptr : uploader.floatSetter(layout.words);
            const GLsizei elements = send && field->stride == layout.words ? size : 1;
            for (GLint item = 0; item < size; item += elements) {
                std::string element = name.c_str();
                if (item) element.replace(element.size() - 3, 3, "[" + std::to_string(item) + "]");
                const auto location = uniformLocation(id, element.c_str());
                if (location < 0) return fail("Missing uniform " + field->name);
                const auto countWords = layout.words * elements;
                values.uniforms.push_back({location, elements, field->index + item * field->stride,
                                           countWords, field->rows, send});
                activeWords += countWords;
            }
        }
        values.previous.resize(activeWords);
        return {};
    }
};

}
