#pragma once
#include "SchemaModel.hpp"
#include "AssetFingerprint.hpp"
#include "ProjectChanges.hpp"

namespace Editor::Schema {
inline Object Field::schema() const {
    Object spec{{"description", hint}};
    switch (kind) {
        case Kind::Style:
            spec["type"] = Array{"string", "object"};
            break;
        case Kind::Sprite:
            spec["type"] = "string";
            spec["pattern"] = R"(^(?:ui/(?!.*\.\.)[^\\\x00]*)?$)";
            break;
        case Kind::Rgba:
            spec["type"] = "string";
            spec["pattern"] = "^#[0-9A-Fa-f]{8}$";
            break;
        case Kind::Pair:
        case Kind::Quad: {
            auto count = kind == Kind::Pair ? 2 : 4;
            Object item{{"type", "number"}};
            if (minimum) item[exclusive ? "exclusiveMinimum" : "minimum"] = *minimum;
            if (maximum) item["maximum"] = *maximum;
            spec["type"] = "array";
            spec["items"] = std::move(item);
            spec["minItems"] = count;
            spec["maxItems"] = count;
            return spec;
        }
        case Kind::Number: spec["type"] = "number"; break;
        case Kind::Integer: spec["type"] = "integer"; break;
        case Kind::String:
            spec["type"] = "string";
            if (capacity) {
                spec["maxLength"] = capacity - 1;
                spec["x-alpha-maxBytes"] = capacity - 1;
            }
            break;
        case Kind::Boolean: spec["type"] = "boolean"; break;
        case Kind::Color:
            spec["oneOf"] = Array{Object{{"type", "integer"}, {"minimum", 0}, {"maximum", 4294967295u}},
                                  Object{{"type", "string"}, {"pattern", "^#[0-9A-Fa-f]{6}([0-9A-Fa-f]{2})?$"}}};
            return spec;
        case Kind::Flag:
            spec["enum"] = Array{false, true, 0, 1};
            return spec;
        case Kind::Children:
            spec["type"] = "array";
            spec["items"] = Object{{"$ref", "#/$defs/widget"}};
            break;
    }
    if (!values.empty()) spec["enum"] = values;
    if (minimum) spec[exclusive ? "exclusiveMinimum" : "minimum"] = *minimum;
    if (maximum) spec["maximum"] = *maximum;
    if (binding) {
        Object target{{"type", "string"}, {"pattern", R"(^\{[^{}: \t\n\r\x00]+\}$)"}};
        return {{"oneOf", Array{std::move(spec), std::move(target)}}};
    }
    return spec;
}

struct Export {
    using Status = Alpha::Engine::Status;
    static Object layout() {
        const auto& model = panels();
        auto properties = [](const Record& record) {
            Object result;
            for (const auto& [name, spec] : record.fields) result[name] = spec.schema();
            return result;
        };
        Array variants, names, reserved;
        for (const auto& [name, field] : model.root.fields) reserved.emplace_back(name);
        for (const auto& [name, record] : model.variants) {
            names.emplace_back(name);
            Object fields = properties(record);
            fields["type"] = Object{{"const", name}};
            variants.emplace_back(Object{{"required", Array{"type"}}, {"properties", std::move(fields)}});
        }
        Object fields = properties(model.base);
        fields["type"] = Object{{"type", "string"}, {"not", Object{{"enum", std::move(names)}}}};
        variants.emplace_back(Object{{"properties", std::move(fields)}});
        Object panel{{"type", "object"}, {"oneOf", std::move(variants)}};
        Object metadataOnly{{"propertyNames", Object{{"enum", std::move(reserved)}}}};
        return {{"type", "object"}, {"maxProperties", 1024}, {"propertyNames", Object{{"minLength", 1}}},
                {"not", std::move(metadataOnly)}, {"properties", properties(model.root)},
                {"additionalProperties", std::move(panel)}};
    }
    static Object widgetTree(const Records& records) {
        Array variants;
        for (const auto& [name, record] : records) {
            Object properties{{"type", Object{{"const", name}}}};
            for (const auto& [key, field] : record.fields) properties[key] = field.schema();
            Object item{{"type", "object"}, {"properties", std::move(properties)},
                        {"required", Array{"type"}}, {"additionalProperties", false}};
            if (record.field("size")) item["not"] = Object{{"required", Array{"size", "fontSize"}}};
            variants.emplace_back(std::move(item));
        }
        Object widget{{"oneOf", std::move(variants)}};
        Array formats{Object{{"$ref", "#/$defs/widget"}}, Object{{"$ref", "#/$defs/layout"}}};
        return {{"title", "Alpha UI widget tree or named layout"}, {"oneOf", std::move(formats)},
                {"$defs", Object{{"widget", std::move(widget)}, {"layout", layout()}}}};
    }
    static Object component(const Record& record) {
        Array fields;
        for (const auto& [name, field] : record.fields) {
            Object properties{{"name", Object{{"const", name}}}, {"value", field.schema()}};
            fields.emplace_back(Object{{"type", "object"}, {"properties", std::move(properties)},
                                       {"required", Array{"name", "value"}}});
        }
        Object list{{"type", "array"}};
        if (fields.empty()) list["maxItems"] = 0;
        else list["items"] = Object{{"oneOf", std::move(fields)}};
        Object properties{{"type", Object{{"const", record.name}}}, {"fields", std::move(list)}};
        return {{"type", "object"}, {"properties", std::move(properties)}, {"required", Array{"type"}}};
    }
    static Object scene(const Records& records, bool origin) {
        Array variants, names;
        for (const auto& [name, record] : records) {
            names.emplace_back(name);
            variants.emplace_back(component(record));
        }
        Object other{{"type", "string"}, {"minLength", 1}, {"not", Object{{"enum", std::move(names)}}}};
        variants.emplace_back(Object{{"type", "object"}, {"required", Array{"type"}},
                                     {"properties", Object{{"type", std::move(other)}}}});
        Object components{{"type", "array"}, {"items", Object{{"$ref", "#/$defs/component"}}}};
        Object entity{{"type", "object"}, {"properties", Object{{"components", std::move(components)}}}};
        Object objects{{"type", "array"}, {"items", std::move(entity)}};
        Object definitions{{"component", Object{{"oneOf", std::move(variants)}}}};
        return {{"title", origin ? "Alpha Origin" : "Alpha scene"}, {"type", "object"},
                {"properties", Object{{"objects", std::move(objects)}}}, {"required", Array{"objects"}},
                {"$defs", std::move(definitions)}};
    }

    static bool ordinary(const Path& path) {
        std::error_code ec;
#ifdef _WIN32
        auto attributes = GetFileAttributesW(path.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
#endif
        return std::filesystem::canonical(path, ec) == path && !ec;
    }
    static bool prepare(const Path& root, const Path& directory) {
        namespace fs = std::filesystem;
        if (!root.is_absolute() || !directory.is_absolute() || !ordinary(root)) return false;
        auto relative = directory.lexically_relative(root);
        if (relative.empty() || directory.lexically_normal() != directory || *relative.begin() == "..") return false;
        auto current = root;
        std::error_code error;
        for (const auto& part : relative) {
            if (part.empty() || part == ".") continue;
            current /= part;
            auto type = fs::symlink_status(current, error).type();
            if (type == fs::file_type::not_found) {
                if (!fs::create_directory(current, error)) return false;
            } else if (type != fs::file_type::directory) return false;
            if (!ordinary(current)) return false;
        }
        return true;
    }

    static Status stage(std::vector<ProjectChange>& changes, const Path& directory, std::string name, Object schema) {
        namespace fs = std::filesystem;
        using Alpha::Engine::fail;
        const auto marker = "Generated by AlphaEditor " + name + " ";
        constexpr View blank = "0000000000000000";
        schema["$schema"] = "https://json-schema.org/draft/2020-12/schema";
        schema["$comment"] = marker + std::string(blank);
        auto text = Codec{}.serialize(schema);
        if (!text) return fail(text.error());
        *text += '\n';
        auto index = text->find(marker);
        if (index == std::string::npos) return fail("Cannot mark generated schema");
        index += marker.size();
        auto header = text->substr(0, index);
        text->replace(index, blank.size(), AssetFingerprint::hash(*text));
        ProjectChange change;
        change.path = directory / name;
        std::error_code ec;
        auto type = fs::symlink_status(change.path, ec).type();
        if (type == fs::file_type::not_found) change.kind = ProjectChange::Kind::Create;
        else {
            if (type != fs::file_type::regular || !ordinary(change.path) ||
                fs::hard_link_count(change.path, ec) != 1 || ec ||
                fs::file_size(change.path, ec) > 16 * 1024 * 1024 || ec) return fail("Unsafe schema path: " + name);
            auto before = Alpha::Engine::readDocumentFile(change.path);
            if (!before) return fail(before.error());
            if (*before == *text) return {};
            if (!before->starts_with(header) || before->size() < index + blank.size())
                return fail("Existing file is not a generated schema: " + name);
            auto digest = before->substr(index, blank.size());
            before->replace(index, blank.size(), blank);
            if (digest != AssetFingerprint::hash(*before)) return fail("Generated schema was modified: " + name);
            before->replace(index, blank.size(), digest);
            change.before = std::move(*before);
        }
        change.after = std::move(*text);
        changes.emplace_back(std::move(change));
        return {};
    }
    static Status write(const Path& root, const Path& directory, const Records& widgets, const Records& components) {
        if (widgets.empty()) return Alpha::Engine::fail("Widget reflection unavailable");
        if (!prepare(root, directory)) return Alpha::Engine::fail("Unsafe schema directory");
        std::vector<ProjectChange> changes;
        auto result = stage(changes, directory, "widgets.schema.json", widgetTree(widgets));
        if (result) result = stage(changes, directory, "scene.schema.json", scene(components, false));
        if (result) result = stage(changes, directory, "origin.schema.json", scene(components, true));
        if (!result || changes.empty()) return result;
        return ProjectChanges::commit(root, changes);
    }
};
}
