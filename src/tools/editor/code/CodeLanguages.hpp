#pragma once
#include "CodeHints.hpp"
#include "CodeKind.hpp"
#include <Alpha/Engine/TextStream.hpp>
#include <Alpha/Engine/WidgetTree.hpp>
#include <concepts>

namespace Editor {
using CodeWords = std::map<std::string, CodeKind, std::less<>>;
struct LanguageData {
    const std::filesystem::path& path;
    CodeWords& words;
    CodeHints& hints;
    static void widgets(CodeWords& target) {
#if ALPHA_HAS_STATIC_REFLECTION
        using namespace Alpha::Engine::UI;
        WidgetSchema::eachWidget([&]<class T>(std::string_view name) {
            target.emplace(name, CodeKind::Widget);
            WidgetSchema::fields<T>([&]<std::meta::info field> {
                target.emplace(std::define_static_string(std::meta::identifier_of(field)), CodeKind::Property);
            });
        });
#else
        add(target, "Column Label Icon", CodeKind::Widget);
        add(target, "wrapText padding gap background anchor", CodeKind::Property);
#endif
        add(target, "fontSize widget id theme style scope screen attachTo readFrom writeTo", CodeKind::Property);
    }
    template<std::size_t N>
    static void add(CodeWords& target, const char (&source)[N], CodeKind kind = CodeKind::Unknown) {
        Alpha::Engine::TextStream<N - 1> stream(std::string_view{source, N - 1});
        for (std::string_view word; stream >> word;) target.try_emplace(std::string(word), kind);
    }
};
struct JsonLanguage {
    static bool accepts(const std::filesystem::path& ext) { return ext == ".json" || ext == ".mat"; }
    static void populate(LanguageData& data) {
        auto& [path, words_, hints] = data;
        if (path.parent_path().filename() == "ui" || path.filename().string().ends_with(".ui.json")) {
            LanguageData::widgets(words_);
            LanguageData::add(words_, "type children id");
        }
        if (path.filename().string().ends_with(".ui.json"))
            LanguageData::add(
                words_,
                "parent anchorMin anchorMax pivot position sizeDelta compact color visible sprite spriteSize "
                "spriteFill text border "
                "normal highlighted selected pressed disabled fade align vertical fontSize "
                "padding spacing alignment controlHeight expandHeight minFontSize wrapText $pixelScale");
        else if (path.parent_path().filename() == "dialogues")
            LanguageData::add(
                words_,
                "characters id name nodes characterId sentences options text nextId entry alternate action");
        else if (path.extension() == ".mat")
            LanguageData::add(words_, "texture shader blend filter r g b a offsetU offsetV scaleU scaleV "
                                      "parameters components variants state alpha additive linear nearest");
        else if (path.filename() == "limits.json")
            LanguageData::add(words_,
                              "objects componentBytes objectNameBytes scriptArgumentBytes widgets vertices "
                              "triangles drawCommands luaBytes luaInstances resources resourceBytes streamBytes worldStateBytes worldSlots worldReads desktop "
                              "ps1 dynamic");
        else if (path.filename() == "scenes.json" || path.parent_path().filename() == "scenes")
            LanguageData::add(
                words_,
                "scenes objects id parent name role Player Block Exit Camera Cube Pyramid x y z rx ry rz "
                "width height depth scaleX scaleY scaleZ unitAlias unitScale color material origin "
                "components type fields value Health PlayerInput player Velocity Spin Camera3D priority "
                "Transform2D Transform3D MeshRenderer Primitive3D CameraView RenderMask RenderLayer RenderTexture "
                "channel mask bits visible target shape model");
        else if (path.parent_path().filename() == "ui")
            LanguageData::add(
                words_, "type children Column Text Button ProgressBar Slider Image id text color onClick "
                        "value min max step font fontSize align anchor padding gap width height background "
                        "referenceWidth referenceHeight window order script interactable");
    }
};
struct LuaLanguage {
    static bool accepts(const std::filesystem::path& ext) { return ext == ".lua"; }
    static void populate(LanguageData& data) {
        auto& [path, words_, hints] = data;
        LanguageData::widgets(words_);
        hints.enableLua();
        LanguageData::add(words_, "math string", CodeKind::Module);
        LanguageData::add(words_, "self ui", CodeKind::Variable);
        LanguageData::add(words_, "assert format print OnEnable OnDisable OnDestroy", CodeKind::Function);
        hints.add("ui:widget(id, key)");
        if (path.parent_path().filename() == "editor")
            LanguageData::add(
                words_,
                "Panel panel background accent textColor button hierarchyWidth inspectorWidth "
                "bottomHeight action Focus Fit Grid Snap Create Build Undo Redo "
                "editor layout Draw Toolbar MenuBar StatusBar Hierarchy Project Scene Inspector Console "
                "Output Terminal Profiler Debug dockTab print "
                "History Row Column "
                "Tabs Custom Field Space Panel describe history checkout historyId savedId head "
                "selection selected "
                "scene sceneName sceneCount count componentAt componentType componentCount "
                "component fieldAt fieldCount "
                "newObject object id parent setParent childAt childCount removeComponent select "
                "camera zoom distance active enabled "
                "visible split gap padding "
                "run pressed mouseX mouseY wheel held key open file fileCount typeCount code "
                "editing replaceCode log "
                "fill outline label field button draw header playing paused frame New New2D "
                "New3D NewChild Unparent Delete DeleteScene "
                "Duplicate AddComponent TogglePlay Pause Step Play Stop Save EditorUI Theme Scripts "
                "Project Files Reload UndoScene "
                "RedoScene SaveScene Preview NewComponent NewScript NewShader NewUI NewMaterial NewDialogue");
        LanguageData::add(
            words_, "ui mount bind state set get onClick onChange createObject destroyObject findObject "
                    "addComponent getComponent self Awake Start Update OnEnable OnDisable OnDestroy string "
                    "format math assert");
        if (!project.build.empty()) {
            hints.read(project.build / "lua/AlphaEngine.lua");
            hints.read(project.build / "lua/GameScripts.lua");
        }
        if (!project.sdk.empty())
            hints.read(std::filesystem::path(project.sdk) / "lib/cmake/AlphaEngine/scripts/LuaEngine.lua.in");
        if (path.parent_path().filename() == "editor") hints.read(project.root / "tools/editor/Editor.lua");
        for (auto api : {"ui:mount(root)", "ui:state(initial)", "ui:bind(deps, compute)", "ui:findObject(id)",
                         "ui:createObject()", "ui:destroyObject(object)",
                         "ui:publish(screen)", "ui:name(object, key)", "ui:attach(child, parent)",
                         "getComponent(type)", "addComponent(type)",
                         "self:getComponent(name)", "Update(dt)", "Start()", "Awake()"})
            hints.add(api);
    }
};
struct SlangLanguage {
    static bool accepts(const std::filesystem::path& ext) { return ext == ".slang" || ext == ".slangh"; }
    static void populate(LanguageData& data) {
        auto& [path, words_, hints] = data;
        LanguageData::add(words_,
                          "float2 float3 float4 float4x4 half Texture2D SamplerState "
                          "ConstantBuffer StructuredBuffer RWStructuredBuffer "
                          "TextureCube Texture2DArray RWTexture2D uint uint2 uint3 uint4 int2 int3 int4 half2 half3 "
                          "half4", CodeKind::Type);
        LanguageData::add(words_, "SV_Position SV_Target SV_DispatchThreadID shader vertex fragment compute numthreads cbuffer",
                          CodeKind::Keyword);
        LanguageData::add(words_, "tint", CodeKind::Parameter);
        LanguageData::add(words_, "shade", CodeKind::Function);
        hints.add("SampleLevel(sampler, location, level)");
        hints.add("smoothstep(min, max, value)");
        hints.add("reflect(direction, normal)");
        hints.add("cross(a, b)");
        for (auto api : {"lerp(x, y, s)", "mul(x, y)", "dot(x, y)", "normalize(x)", "saturate(x)",
                         "clamp(x, min, max)", "Sample(sampler, location)"})
            hints.add(api);
    }
};
struct CppLanguage {
    static bool accepts(const std::filesystem::path&) { return true; }
    static void populate(LanguageData& data) {
        auto& [path, words_, hints] = data;
        LanguageData::add(words_, "Alpha Engine UI", CodeKind::Namespace);
        LanguageData::add(words_, "Runtime Status GameObject Transform Game GameCanvas WidgetTree LuaScreen JsonScreen", CodeKind::Type);
        LanguageData::add(words_, "createObject destroyObject getComponent addComponent addBehaviour frame tick", CodeKind::Function);
        LanguageData::widgets(words_);
        for (auto api : {"canvas.widget(screen, key)", "canvas.reparent(child, parent)", "canvas.findObject(id)",
                         "canvas.createObject()", "canvas.destroyObject(id)", "canvas.frame(width, height, keys, painter)",
                         "canvas.requestFocus(id)", "canvas.focus()", "canvas.size()", "canvas.viewport()",
                         "canvas.setViewport(bounds)", "tree.widget(screen, key)", "tree.publish(screen)",
                         "tree.name(id, key)", "tree.attach(id, parent)", "tree.node(type, parent)",
                         "tree.style(id, theme, style)", "tree.find(id)", "tree.set(id, type, key, value)",
                         "tree.bind(id, type, outgoing, address)", "tree.create()", "tree.destroy(id)",
                         "tree.access(id)", "tree.at(index)", "tree.clear()", "tree.size()", "tree.empty()"})
            hints.add(api);
        for (auto api :
             {"createObject(name)", "getComponent<T>()", "addComponent<T>()", "start(Runtime&, Scenes&)",
              "update(Runtime&, Scenes&, float, const Commands&)", "draw(Runtime&, Scenes&)"})
            hints.add(api);
        LanguageData::add(words_, "Phase Resource Simulation Physics Animation Rendering", CodeKind::Type);
        words_.emplace("between", CodeKind::Function);
        words_.emplace("template for", CodeKind::Keyword);
        for (const auto& entry : ReflectionHelp::entries)
            if (!entry.key().starts_with("std::meta::access_context::"))
                words_.emplace(entry.name(), entry.signature.contains('(') ? CodeKind::Function : CodeKind::Type);
        hints.enableRuntime();
    }
};

template<class Service>
concept CodeLanguage = requires(LanguageData& data, const std::filesystem::path& ext) {
    { Service::accepts(ext) } -> std::same_as<bool>;
    { Service::populate(data) } -> std::same_as<void>;
};

template<CodeLanguage... Services> struct LanguageRegistry {
    static void load(LanguageData data, CodeWords& keywords_, bool lua_, bool json_) {
        auto& [path, words_, hints] = data;
        auto ext = path.extension();
        hints = {};
        keywords_.clear();
        static constexpr char luaKeys[] = "and break do else elseif end false for function if in local nil not or repeat "
                           "return then true until while";
        static constexpr char cppKeys[] = "auto bool break case class const constexpr continue default do else enum false "
                           "float for if int namespace public private return static struct template true "
                           "unsigned using void while include define endif pragma alignas alignof and asm bitand "
                           "catch char char8_t concept consteval constinit const_cast co_await co_return co_yield "
                           "decltype default delete dynamic_cast double explicit export extern final friend goto "
                           "import inline long module mutable new noexcept nullptr operator or override protected "
                           "reinterpret_cast requires short signed sizeof static_assert static_cast switch this "
                           "throw try typedef typeid typename union virtual volatile wchar_t out in inout uniform "
                           "groupshared interface extension __target_switch";
        if (json_) LanguageData::add(keywords_, "true false null", CodeKind::Keyword);
        else if (lua_) LanguageData::add(keywords_, luaKeys, CodeKind::Keyword);
        else LanguageData::add(keywords_, cppKeys, CodeKind::Keyword);
        words_ = keywords_;
        (void)((Services::accepts(ext) && (Services::populate(data), true)) || ...);
        if (json_) return;
        hints.exportNames([&](std::string name) { words_.insert_or_assign(std::move(name), CodeKind::Function); });
#if ALPHA_HAS_STATIC_REFLECTION
        auto reflect = [&]<class T> {
            using namespace std::meta;
            words_.emplace(identifier_of(^^T), CodeKind::Type);
            static constexpr auto fields =
                std::define_static_array(nonstatic_data_members_of(^^T, access_context::unprivileged()));
            template for (constexpr auto member : fields) words_.emplace(identifier_of(member), CodeKind::Field);
        };
        [&]<class Canvas> {
            if constexpr (requires { Canvas::eachType(reflect); }) Canvas::eachType(reflect);
            else LanguageData::add(words_, "Canvas RectTransform Button ProgressBar Slider", CodeKind::Type);
        }.template operator()<Alpha::Engine::UI::GameCanvas>();
#endif
    }
};
using EditorLanguages = LanguageRegistry<JsonLanguage, LuaLanguage, SlangLanguage, CppLanguage>;
}
