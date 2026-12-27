#pragma once

#include <Alpha/Engine/Authoring/JsonSource.hpp>
#include <Alpha/Engine/SaveFile.hpp>

namespace Editor {
class ComponentScenes {
    using Span = Alpha::Engine::Authoring::JsonSource::Span;
    using Value = Alpha::Json::Value;
    struct Edit {
        std::size_t start, end;
        std::string text;
    };
    const std::string& from_;
    const std::string& to_;
    std::vector<Edit> edits_;

    void list(const Span& span, const Alpha::Json::Array& values, bool overrides) {
        std::size_t run = values.size();
        auto flush = [&](std::size_t i) {
            if (run == values.size()) return;
            auto& children = span.children;
            auto first = children[run].range.begin;
            auto end = children[i-1].range.end;
            if (i == values.size() && run) first = children[run-1].range.end;
            else if (i < values.size()) end = children[i].range.begin;
            edits_.push_back({first, end, {}});
            run = values.size();
        };
        for (std::size_t i = 0; i < values.size(); ++i) {
            const auto& item = span.children[i];
            const auto* type = overrides ? &values[i] : values[i].find("type");
            const auto* name = type ? type->getIf<std::string>() : nullptr;
            auto replacement = name ? *name : std::string{};
            bool match = !overrides && replacement == from_;
            if (match) replacement = to_;
            if (overrides && (replacement == "removed:" + from_ || replacement == "material:" + from_ ||
                              replacement.starts_with("field:" + from_ + ":"))) {
                replacement.replace(replacement.find(':') + 1, from_.size(), to_);
                match = true;
            }
            if (!match) {
                flush(i);
                continue;
            }
            if (to_.empty()) {
                if (run == values.size()) run = i;
            } else {
                auto range = (overrides ? item : item.field("type")).range;
                edits_.push_back({range.begin, range.end, Alpha::Json::Codec{}.serialize(replacement).value()});
            }
        }
        flush(values.size());
    }
    void visit(const Span& span, const Value& value) {
        if (auto* object = value.getIf<Alpha::Json::Object>()) {
            for (const auto& child : span.children) {
                const auto& field = object->at(child.key);
                if (auto* array = field.getIf<Alpha::Json::Array>();
                    array && (child.key == "components" || child.key == "originOverrides"))
                    list(child, *array, child.key == "originOverrides");
                else visit(child, field);
            }
        } else if (auto* array = value.getIf<Alpha::Json::Array>()) {
            for (std::size_t i = 0; i < array->size(); ++i) visit(span.children[i], (*array)[i]);
        }
    }
    ComponentScenes(const std::string& from, const std::string& to) : from_(from), to_(to) {}

  public:
    static Alpha::Engine::Status rewrite(std::string& bytes, const std::string& from, const std::string& to) {
        using namespace Alpha::Engine;
        std::string_view text(bytes);
        if (text.starts_with("\xef\xbb\xbf")) text.remove_prefix(3);
        if (!text.contains(from) && !text.contains("\\u")) return {};
        Value value;
        auto tree = Authoring::JsonSource::parse(text, value);
        if (!tree) return fail(" - invalid scene or Origin JSON");
        ComponentScenes patch(from, to);
        patch.visit(*tree, value);
        if (patch.edits_.empty()) return {};
        std::string result(bytes, 0, bytes.size() - text.size());
        std::size_t pos{};
        for (const auto& edit : patch.edits_) {
            result += text.substr(pos, edit.start - pos);
            result += edit.text;
            pos = edit.end;
        }
        result += text.substr(pos);
        bytes = std::move(result);
        return {};
    }
};
}
