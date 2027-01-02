#include "SchemaCatalog.hpp"
#include "SchemaCursor.hpp"
#include "SchemaValidation.hpp"
#include "SchemaExport.hpp"
#include "PlayApi.hpp"
#include "EditorProject.hpp"
#include <Alpha/Engine/Authoring/SceneObject.hpp>
#include <Alpha/Engine/WidgetSchema.hpp>
#include <Alpha/Engine/WidgetLayout.hpp>
#include <charconv>
#include <limits>

namespace Editor {
namespace Schema {
template<class T>
Field& describe(Record& record, View key, bool color = false) {
    constexpr auto kind = std::is_array_v<T> || std::is_same_v<T, std::string> ? Kind::String :
                          std::is_same_v<T, bool> ? Kind::Boolean :
                          std::is_integral_v<T> ? Kind::Integer : Kind::Number;
    auto& spec = record.add(key, color ? Kind::Color : kind);
    if constexpr (std::is_same_v<T, float>) spec.hint = record.name + "." + std::string(key) + "  float";
    if constexpr (std::is_array_v<T>) spec.capacity = std::extent_v<T>;
    if constexpr (std::is_arithmetic_v<T> && !std::is_same_v<T, bool>) {
        spec.minimum = double(std::numeric_limits<T>::lowest());
        spec.maximum = double((std::numeric_limits<T>::max)());
    }
    return spec;
}

const Records& widgets() {
    static const auto data = [] {
        Records result;
#if ALPHA_HAS_STATIC_REFLECTION
        using namespace Alpha::Engine::UI;
        WidgetSchema::eachWidget([&]<class T>(View type) {
            auto& record = result[std::string(type)];
            record.name = type;
            WidgetSchema::properties<T>([&]<std::meta::info property> {
                using TField = Alpha::Engine::binary::FieldType<property>;
                constexpr auto key = std::meta::identifier_of(property);
                describe<TField>(record, key, WidgetSchema::color(property));
                if (key == "size") describe<TField>(record, "fontSize");
            });
            for (auto name : {"id", "style", "attachTo", "readFrom", "writeTo"})
                record.add(name, Kind::String);
            if (type != "Canvas" && type != "Column")
                for (auto name : {"tweenMs", "tweenDelayMs", "tweenX", "tweenY", "tweenEase", "tweenLoop"})
                    record.add(name, Kind::Number);
            if (type == "Canvas" || type == "Column" || Arrangement::accepts(type)) {
                record.add("screen", Kind::String);
                record.add("theme", Kind::String);
            }
            if (type == "Column") record.add("$schema", Kind::String);
            if (type == "Button") record.add("onClick", Kind::String);
            if (type == "Button" || type == "Label" || type == "Icon" || type == "ProgressBar" || type == "Slider")
                record.add("script", Kind::String);
            if (type == "Slider" || type == "ProgressBar") {
                record.add("min", Kind::Number);
                record.add("max", Kind::Number);
                record.add("value", Kind::Number).binding = true;
            }
            record.add("scope", Kind::String).options({"", "Self", "Subtree", "Children", "Descendants"});
            record.add("children", Kind::Children);
        });
        result.emplace("Text", result.at("Label"));
        result.emplace("Image", result.at("Icon"));
#endif
        return result;
    }();
    return data;
}

#if ALPHA_HAS_STATIC_REFLECTION
template<class T>
void panelFields(Record& record) {
    using namespace std::meta;
    using namespace Alpha::Engine::UI;
    static constexpr auto members = std::define_static_array(
        nonstatic_data_members_of(^^T, access_context::unprivileged()));
    template for (constexpr auto member : members) {
        constexpr auto key = identifier_of(member);
        using Type = Alpha::Engine::binary::FieldType<member>;
        constexpr bool common = std::is_same_v<T, WidgetSpec>;
        if constexpr (key != "themedButton" && !std::is_same_v<Type, Arrangement> &&
                      !std::is_same_v<Type, std::shared_ptr<const Group>> &&
                      !std::is_same_v<Type, std::optional<Separator>>) {
            record.fields.erase(key);
            if constexpr (std::is_same_v<Type, WidgetSpec::Pair> || std::is_same_v<Type, std::array<float, 4>>) {
                auto& field = record.add(key, std::is_same_v<Type, WidgetSpec::Pair> ? Kind::Pair : Kind::Quad);
                if (key == "anchorMin" || key == "anchorMax" || key == "pivot") field.bounds(0, 1);
                else field.bounds(key == "border" || key == "spriteSize" ? 0 : -16384, 16384, key == "spriteSize");
            } else if constexpr (std::is_same_v<Type, unsigned>) {
                if (key == "columns") record.add(key, Kind::Integer).bounds(0, 16384);
                else record.add(key, Kind::Rgba);
            } else if constexpr (std::is_same_v<Type, float>) {
                auto& field = describe<Type>(record, key);
                if (key == "fontSize" || key == "titleSize") field.bounds(0, 256, true);
                else if (key == "minFontSize") field.bounds(0, 256);
                else if (!common || key == "fade") field.bounds(0, 16384, key == "minCellWidth");
                else field.bounds(-16384, 16384);
            } else if constexpr (key == "sprite") record.add(key, Kind::Sprite);
            else describe<Type>(record, key);
        }
    }
}
#endif

const Panels& panels() {
    static const auto data = [] {
        Panels result;
#if ALPHA_HAS_STATIC_REFLECTION
        using namespace Alpha::Engine::UI;
        auto& root = result.root;
        root.name = "WidgetLayout";
        root.add("$theme", Kind::String);
        root.add("$style", Kind::Style);
        root.add("$pixelScale", Kind::Number).bounds(0, 16, true);
        auto& base = result.base;
        base.name = "WidgetSpec";
        panelFields<WidgetSpec>(base);
        base.add("style", Kind::String);
        base.add("role", Kind::String);
        base.add("scope", Kind::String).options({"", "Self", "Subtree", "Children", "Descendants"});
        base.add("type", Kind::String).suggestions =
            {"Panel", "Label", "Text", "Button", "Group", "Separator", "Grid", "Row", "Flow"};
        auto variant = [&]<class T>() {
            auto name = std::string(WidgetSchema::name<T>());
            auto& item = result.variants.emplace(name, base).first->second;
            item.name = name;
            panelFields<T>(item);
        };
        variant.template operator()<Row>();
        variant.template operator()<Grid>();
        variant.template operator()<Flow>();
        variant.template operator()<Group>();
        variant.template operator()<Separator>();
#endif
        return result;
    }();
    return data;
}

Records sceneComponents() {
    using namespace Alpha::Engine::Authoring;
    Records result;
    SceneObject<LevelFormat> object;
    for (auto type : {"Transform2D", "Transform3D", "Rectangle", "Primitive3D", "MeshRenderer"}) {
        auto& record = result[type];
        record.name = type;
        SceneComposition<LevelFormat>::visit(object, type, [&](View key, auto& value, auto) {
            auto& field = describe<std::remove_cvref_t<decltype(value)>>(record, key);
            if (key == "shape") field.options({"Cube", "Pyramid"});
        });
    }
    return result;
}

Record describe(const ComponentSource& source) {
    Record result;
    result.name = source.value.type;
    for (const auto& field : source.value.fields) {
        const auto& name = field.name;
        auto bounds = std::ranges::find(source.numbers, name, &ComponentNumber::field);
        auto& spec = result.add(name, field.text ? Kind::String :
                                bounds != source.numbers.end() && bounds->integral ? Kind::Integer : Kind::Number);
        if (bounds != source.numbers.end()) {
            spec.minimum = bounds->minimum;
            spec.maximum = bounds->maximum;
        }
        bool off{}, on{};
        for (const auto& choice : source.choices) {
            if (choice.field != name) continue;
            off |= choice.label == "Off" && choice.value == 0;
            on |= choice.label == "On" && choice.value == 1;
            char data[64];
            auto [end, error] = std::to_chars(data, data + sizeof(data), choice.value);
            if (error != std::errc{}) continue;
            auto& option = spec.suggestions.emplace_back(data, end);
            spec.hint += "  " + option + "=" + choice.label;
            if (bounds == source.numbers.end()) spec.values.emplace_back(choice.value);
        }
        if (spec.values.size() == 2 && off && on) {
            spec.kind = Kind::Flag;
            spec.hint += "  true/false";
        }
    }
    return result;
}
}

struct SchemaCatalog::Data {
    Path root;
    unsigned revision{1};
    Schema::Records components = Schema::sceneComponents();
    struct LastHint {
        Path path;
        std::string before, key, suffix;
        View result;
    } hint;
    const auto& records(Schema::Format format) const {
        return format == Schema::Format::Widgets || format == Schema::Format::Layout ? Schema::widgets() : components;
    }
};

SchemaCatalog::SchemaCatalog(Path root) : data_(std::make_unique<Data>()) {
    data_->root = std::move(root);
}
SchemaCatalog::~SchemaCatalog() = default;
SchemaCatalog& SchemaCatalog::shared() {
    static SchemaCatalog catalog;
    return catalog;
}

void SchemaCatalog::bind(std::span<const ComponentSource> sources) {
    auto types = Schema::sceneComponents();
    for (const auto& source : sources)
        if (!source.value.type.empty()) types.try_emplace(source.value.type, Schema::describe(source));
    data_->hint = {};
    data_->components = std::move(types);
    ++data_->revision;
}
unsigned SchemaCatalog::revision() const { return data_->revision; }

bool SchemaCatalog::complete(const Path& path, View before, View prefix, std::vector<std::string>& choices,
                             View suffix, CodeKind* kind) const {
    auto format = Schema::format(path);
    if (format == Schema::Format::Other) return false;
    return Schema::Cursor(before, suffix).offer(format, data_->records(format), [&](View name, View) {
        if (name != prefix && name.starts_with(prefix) && choices.size() < 128) choices.emplace_back(name);
    }, kind);
}
SchemaCatalog::View SchemaCatalog::hint(const Path& path, View before, View key, View suffix) const {
    auto& cache = data_->hint;
    constexpr auto limit = Schema::Cursor::limit;
    if (before.size() > limit) before.remove_prefix(before.size() - limit);
    suffix = suffix.substr(0, limit);
    if (cache.key == key && cache.path == path && cache.before == before && cache.suffix == suffix)
        return cache.result;
    auto format = Schema::format(path);
    if (format == Schema::Format::Other) return {};
    View result;
    Schema::Cursor(before, suffix).offer(format, data_->records(format), [&](View name, View detail) {
        if (key == name) result = detail;
    });
    cache.path = path;
    cache.before = before;
    cache.key = key;
    cache.suffix = suffix;
    return cache.result = result;
}
std::optional<SchemaCatalog::Issue> SchemaCatalog::validate(const Path& path, View text,
                                                           const Alpha::Json::Value& parsed) const {
    const auto format = Schema::format(path);
    if (format == Schema::Format::Other) return {};
    return Schema::Validation(data_->records(format)).check(format, text, parsed);
}
Alpha::Engine::Status SchemaCatalog::exportTo(const Path& directory) const {
    return Schema::Export::write(data_->root.empty() ? project.root : data_->root, directory,
                                 Schema::widgets(), data_->components);
}
}
