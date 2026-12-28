#pragma once
#include <Alpha/Json/Json.hpp>
#include <algorithm>
#include <string_view>

namespace Alpha::Engine::Authoring {
class EditorLayoutSource {
    using Value = Alpha::Json::Value;
    using Array = Alpha::Json::Array;
    using Object = Alpha::Json::Object;
    std::string source_;
    unsigned count_{};

    static const std::string* text(const Value& object, std::string_view key) {
        const auto* field = object.find(key);
        return field ? field->getIf<std::string>() : nullptr;
    }
    static bool identifier(std::string_view name) {
        return !name.empty() && name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789")
            == std::string_view::npos && !(name.front() >= '0' && name.front() <= '9');
    }
    bool property(const Value& value) {
        if (auto* expression = text(value, "lua")) {
            source_ += *expression;
            return true;
        }
        if (auto* string = value.getIf<std::string>()) {
            source_ += '"';
            for (unsigned char c : *string) {
                if (c == '"' || c == '\\') source_ += '\\';
                if (c < 32) {
                    source_ += '\\';
                    source_ += char('0' + c / 100);
                    source_ += char('0' + c / 10 % 10);
                    source_ += char('0' + c % 10);
                } else source_ += char(c);
            }
            source_ += '"';
            return true;
        }
        if (value.getIf<Object>() || value.getIf<Array>() || value.getIf<std::nullptr_t>()) return false;
        auto scalar = Alpha::Json::Codec{}.serialize(value);
        if (!scalar) return false;
        source_ += *scalar;
        return true;
    }
    bool widget(const Value& node, unsigned depth) {
        auto* type = text(node, "type");
        auto* properties = node.find("properties");
        auto* children = node.find("children");
        if (depth >= 32 || ++count_ > 4096 || !type || !identifier(*type) ||
            !properties || !properties->getIf<Object>() || !children || !children->getIf<Array>()) return false;
        source_ += *type + "{";
        for (auto& [key, value] : *properties->getIf<Object>()) {
            if (!identifier(key)) return false;
            source_ += key + "=";
            if (!property(value)) return false;
            source_ += ',';
        }
        for (auto& child : *children->getIf<Array>()) {
            if (!widget(child, depth + 1)) return false;
            source_ += ',';
        }
        source_ += '}';
        return true;
    }
  public:
    static Alpha::Json::Result<std::string> compile(const Value& document) {
        auto* type = text(document, "type");
        auto* blocks = document.find("blocks");
        if (!type || *type != "EditorUI" || !blocks || !blocks->getIf<Array>())
            return std::unexpected("Expected an EditorUI document");
        EditorLayoutSource builder;
        bool layout = false;
        for (auto& block : *blocks->getIf<Array>()) {
            if (auto* script = text(block, "lua")) {
                builder.source_ += *script;
                continue;
            }
            auto* call = text(block, "call");
            auto* root = block.find("root");
            if (!call || (*call != "ui:mount" && *call != "editor:layout") || !root)
                return std::unexpected("Invalid editor layout block");
            layout |= *call == "editor:layout";
            builder.source_ += *call + "(";
            if (!builder.widget(*root, 0)) return std::unexpected("Invalid editor widget");
            builder.source_ += ')';
        }
        if (!layout) return std::unexpected("Missing editor layout");
        return std::move(builder.source_);
    }
};
}
