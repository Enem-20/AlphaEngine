#pragma once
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
  public:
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
                auto bytes = readDocumentFile(assets / ShaderReflection::packet(base.shader));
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
        } else if (field ? field->kind == Kind::Texture : key == "shader" || key == "texture" ||
                   key == "filter" || key == "blend") {
            (*target)[key] = input;
        } else {
            if (field && field->width() > 1 && !input.starts_with('[')) input = "[" + input + "]";
            auto v = Alpha::Json::Codec{}.parse(input);
            if (!v) return fail("Invalid value for " + key);
            if (field) {
                if (field->kind == Kind::Float)
                    if (auto i = v->getIf<std::int64_t>()) *v = Value(double(*i));
                Material test;
                if (auto s = MaterialDocument::parameter(test, key, *v); !s) return fail(s.error());
                if (test.parameters.empty() || !compatible(*field, test.parameters.front()))
                    return fail("Expected " + field->type());
            }
            (*target)[key] = std::move(*v);
        }
        return Alpha::Json::Codec{}.serialize(next);
    }
};
}
