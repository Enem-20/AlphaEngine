#pragma once
#include "EditorProject.hpp"
#include "InspectorRows.hpp"
#include "MaterialDraft.hpp"
#include <cctype>
#include <Alpha/Engine/Authoring/PropertyAccess.hpp>
#include "StageField.hpp"
#include "MaterialPreview.hpp"

namespace Editor {
class MaterialStage {
    using Path = std::filesystem::path;
    using Kind = ShaderReflection::Kind;
    MaterialDraft model_;
    MaterialPreview preview_;
    int scroll_{}, shaderScroll_{};
    std::function<void(const std::string&)> publish_;
    template<class Enum>
    static StageField::Options choices() {
        StageField::Options options;
        Alpha::Engine::Authoring::visitEnumerators<Enum>([&]<Enum>(std::string_view name) {
            std::string key(name);
            key.front() = char(std::tolower(static_cast<unsigned char>(key.front())));
            options.emplace_back(name, std::move(key));
        });
        return options;
    }
    Status update(Result<std::string> next) {
        if (!next) return fail(next.error());
        if (auto s = change(*next); !s) return s;
        publish_(*next);
        return {};
    }
  public:
    Path path;
    StageField field;
    void refresh() {
        model_.reflect(project.bin / "assets");
        preview_.invalidate();
    }
    Status change(const std::string& text) {
        auto previous = model_.base.shader;
        if (auto s = model_.load(text); !s) return s;
        model_.reflect(project.bin / "assets", previous != model_.base.shader);
        preview_.invalidate();
        return {};
    }
    Status open(const CodeDocument& document, auto publish) {
        path = document.path;
        publish_ = std::move(publish);
        return change(document.text);
    }
    void rejected(std::string error) { model_.warning = std::move(error); }
    void hierarchy(Surface& ui, int width, int bottom, const auto& shaders) {
        preview_.hierarchy(ui,width,bottom,field);
        constexpr int first = 187;
        if (bottom < first + 25) return;
        ui.text({10,first-27,width-20,24},"Project shaders",Palette::heading);
        int rows = (bottom - first) / 25;
        shaderScroll_ = std::clamp(shaderScroll_ + ui.scroll({0,first,width,bottom-first}), 0,
                                   std::max(0,int(shaders.size())-rows));
        for (int i=shaderScroll_; i<std::min(int(shaders.size()),shaderScroll_+rows); ++i) {
            const auto& key = shaders[i];
            if (ui.button({5,first+25*(i-shaderScroll_),width-10,23},Path(key).filename().string(),
                          model_.base.shader==key, Editor::project.files().editable(path))) {
                if (auto s = update(model_.edit("shader",key)); !s) field.error = s.error();
                else field.error.clear();
            }
        }
    }
    Path inspector(Surface& ui, int x, int w, bool modified,auto openGraph) {
        ui.text({x,44,w,24}, modified ? "Material *" : "Material", Palette::heading);
        ui.text({x,72,w,24}, path.filename().string());
        const int third=w/3;
        if (ui.button({x,100,third-2,24}, "Source")) return path;
        if (ui.button({x+third+1,100,third-2,24}, "Shader", false, !model_.base.shader.empty())) {
            auto shader = project.root / "assets" / model_.base.shader;
            if (shader.extension().empty()) shader += ".slang";
            return shader;
        }
        Box graph{x+third*2+2,100,w-third*2-2,24};
        if (ui.button(graph,"Graph",false,!modified && !field.active())) openGraph(path);
        if (modified && ui.hover(graph))
            ui.text({x,128,w,24},"Save the material first",Palette::warning);
        else ui.text({x,128,w,24}, field.error.empty() ? model_.warning : field.error, Palette::error);
        constexpr const char* tintScale[] = {"r","g","b","a","scaleU","scaleV"};
        constexpr const char* offsets[] = {"offsetU","offsetV"};
        InspectorRows rows(ui, {x,154,w,ui.height-182}, scroll_, [&] {
            constexpr int baseProperties = 4, headings = 2;
            return baseProperties + headings + model_.shader.fields.size() * 2 + model_.orphaned.size() +
                   std::size(tintScale) + std::size(offsets);
        }, !field.active());
        auto property = [&](std::string name, std::string fallback = {}, const StageField::Options& options = {}) {
            int y = rows.next();
            if (y < 0) return;
            field.draw(ui,{x,y,w,23},name,model_.value(name,false,fallback),
                [this,name](std::string v) { return update(model_.edit(name,std::move(v))); },
                StageField::Type::Text,options,true,nullptr,
                [name](std::string_view value) { return MaterialDraft::validate(name,value); });
        };
        property("shader");
        property("texture");
        static const auto blends = choices<MaterialBlend>();
        static const auto filters = choices<MaterialFilter>();
        property("blend", std::string(MaterialRules::defaultBlend), blends);
        property("filter", std::string(MaterialRules::defaultFilter), filters);
        if (int y = rows.next(); y >= 0) ui.text({x,y,w,23},"Shader parameters",Palette::heading);
        std::string reset;
        for (const auto& f : model_.shader.fields) {
            int header = rows.next();
            int y = rows.next();
            if (header < 0 && y < 0) continue;
            auto label = f.name + " (" + f.type() + ")";
            if (header >= 0) ui.text({x,header,w,23},label);
            if (y < 0) continue;
            auto v = model_.value(f.name,true);
            if (ui.button({x+w-29,y,29,23},"R",false,!v.empty())) reset = f.name;
            StageField::Options options;
            if (f.kind == Kind::Bool) options = {{"Auto",""},{"On","true"},{"Off","false"}};
            field.draw(ui,{x,y,w-32,23},std::move(label),v,
                       [this,f](std::string value) { return update(model_.edit(f.name,std::move(value),&f)); },
                       StageField::Type::Text,options,false,nullptr,
                       [f](std::string_view value) { return MaterialDraft::validate(f.name,value,&f); });
        }
        for (const auto& key : model_.orphaned) {
            int y = rows.next();
            if (y >= 0 && ui.button({x,y,w,23},"Remove unmatched: " + key)) reset = key;
        }
        if (int y = rows.next(); y >= 0) ui.text({x,y,w,23},"Tint and UV",Palette::heading);
        for (auto key : tintScale) property(key,"1");
        for (auto key : offsets) property(key,"0");
        if (!reset.empty())
            if (auto s = update(model_.edit(reset,{},nullptr,true)); !s) field.error = s.error();
        return {};
    }
    Status draw(Runtime& runtime, Surface& ui, Box region, PreviewTiles& tiles, bool busy,
                bool& close, auto request) {
        return preview_.draw(runtime, ui, region, tiles, busy, close, request, model_);
    }
};
}
