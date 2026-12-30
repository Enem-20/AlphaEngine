#pragma once
#include "EditorProject.hpp"
#include <Alpha/Engine/Authoring/ShaderReflection.hpp>
#include <Alpha/Engine/MaterialDocument.hpp>
#include <Alpha/Engine/SaveFile.hpp>

namespace Editor {
using Alpha::Engine::Authoring::ShaderReflection;

class MaterialDraft {
    using Value = Alpha::Json::Value;
    using Object = Alpha::Json::Object;
    using Field = ShaderReflection::Field;
    using Kind = ShaderReflection::Kind;
    Value doc_;
    std::string shaderError_;
    static bool compatible(const Field& f, const MaterialParameter& p) {
        return p.kind == f.kind && p.rows.size() == size_t(f.rows) * f.width();
    }
    static std::string expected(const Field& field) {
        if (field.rows)
            return "Expected " + field.type() + ". Use " + std::to_string(field.rows) + " rows of " +
                   std::to_string(field.width()) + " numbers in nested brackets.";
        if (field.kind == Kind::Int) return "Use a whole number from -2147483648 to 2147483647.";
        if (field.kind == Kind::Bool) return "Use true or false.";
        if (field.kind == Kind::Float) return "Use a finite float, for example 0.5.";
        return "Expected " + field.type() + ". Enter " + std::to_string(field.width()) + " comma-separated numbers.";
    }
    static Result<Value> decode(const std::string& key, std::string_view input, const Field* field) {
        if (field ? field->kind == Kind::Texture : key == "shader" || key == "texture") {
            if (!MaterialRules::relativePath(input))
                return fail("Use a path relative to assets without '..', for example " +
                            std::string(!field && key == "shader" ? "shaders/lit.slang" : "textures/wood.png"));
            return Value(input);
        }
        if (!field && (key == "filter" || key == "blend")) return Value(input);
        std::string vector;
        if (field && field->width() > 1 && !input.starts_with('[')) {
            vector = "[" + std::string(input) + "]";
            input = vector;
        }
        auto value = Alpha::Json::Codec{}.parse(input);
        Material test;
        if (!field) {
            if (!value || !MaterialDocument::field(test, key, *value))
                return fail(key.size() == 1 && std::string_view("rgba").contains(key.front()) ?
                            "Use a tint from 0 to 1, for example 0.5." :
                            "Use a finite number from -3.4e38 to 3.4e38.");
        } else {
            if (!value) return fail(expected(*field));
            if (field->kind == Kind::Float)
                if (auto i = value->getIf<std::int64_t>()) *value = Value(double(*i));
            if (!MaterialDocument::parameter(test, key, *value) || test.parameters.empty() ||
                !compatible(*field, test.parameters.front())) return fail(expected(*field));
        }
        return std::move(*value);
    }
  public:
    static Status validate(const std::string& key, std::string_view input, const Field* field = nullptr) {
        if (input.empty() && (field || key == "texture" || key == "shader")) return {};
        auto value = decode(key, input, field);
        if (!value) return fail(value.error());
        return {};
    }
    Material base, sample;
    ShaderReflection shader;
    std::string warning;
    std::vector<std::string> orphaned;
    Status load(const std::string& text) {
        auto json = Alpha::Json::Codec{}.parse(text);
        if (!json) return fail(json.error());
        auto decoded = MaterialDocument::fromJson(*json);
        if (!decoded) return fail(decoded.error());
        doc_ = std::move(*json);
        base = std::move(**decoded);
        return {};
    }
    void reflect(const std::filesystem::path& assets, bool reload = true) {
        if (reload) {
            shaderError_.clear();
            shader.fields.clear();
            if (!base.shader.empty()) {
                auto bytes = Editor::project.files().read(assets / ShaderReflection::packet(base.shader));
                if (!bytes) shaderError_ = "Shader not built. Click Reload";
                else if (auto result = ShaderReflection::decode(*bytes)) shader = std::move(*result);
                else shaderError_ = result.error();
            }
        }
        warning = shaderError_;
        orphaned.clear();
        sample = base;
        sample.components.clear();
        sample.variants.clear();
        sample.parameters.clear();
        if (base.shader.empty() && !base.variants.empty()) warning = "Choose a base shader for preview";
        for (auto& p : base.parameters) {
            auto f = std::ranges::find(shader.fields, p.name, &Field::name);
            if (f == shader.fields.end() || !compatible(*f, p)) orphaned.push_back(p.name);
        }
        for (auto& f : shader.fields) {
            auto it = std::ranges::find(base.parameters, f.name, &MaterialParameter::name);
            if (it != base.parameters.end() && compatible(f, *it)) sample.parameters.push_back(*it);
            else if (f.kind == Kind::Texture) {
                if (base.texture.empty()) warning = "Assign texture: " + f.name;
                else sample.parameters.push_back({f.name, f.kind, {}, 0, base.texture});
            } else if (f.rows > 4096) warning = "Array too large to preview";
            else {
                auto& p = sample.parameters.emplace_back();
                p.name = f.name;
                p.kind = f.kind;
                p.numbers.fill(1.f);
                p.integer = 1;
                p.rows.assign(f.rows * f.width(), 1.f);
            }
        }
    }
    std::string value(const std::string& name, bool uniform, std::string fallback = {}) const {
        auto* root = uniform ? doc_.find("parameters") : &doc_;
        auto* v = root ? root->find(name) : nullptr;
        if (!v) return fallback;
        if (auto text = v->getIf<std::string>()) return *text;
        return Alpha::Json::Codec{}.serialize(*v).value_or("");
    }
    Result<std::string> edit(const std::string& key, std::string input, const Field* field = nullptr,
                             bool reset = false) const {
        auto next = doc_;
        auto& root = *next.getIf<Object>();
        Object* target = &root;
        if (field || reset) {
            auto& params = root.try_emplace("parameters", Object{}).first->second;
            target = params.getIf<Object>();
            if (!target) return fail("Invalid parameters");
        }
        if (reset || (input.empty() && (field || key == "texture" || key == "shader"))) {
            target->erase(key);
            if (target != &root && target->empty()) root.erase("parameters");
        } else {
            auto v = decode(key, input, field);
            if (!v) return fail(v.error());
            (*target)[key] = std::move(*v);
        }
        return Alpha::Json::Codec{}.serialize(next);
    }
};
}
