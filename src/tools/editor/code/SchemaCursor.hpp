#pragma once
#include "CodeKind.hpp"
#include "SchemaModel.hpp"

namespace Editor::Schema {
class Cursor {
    View before_, after_;
    bool quoted_{}, dollar_{};

    static View trim(View text) {
        return text.substr(0, text.find_last_not_of(" \r\n\t") + 1);
    }
    static View object(View text, char open = '{', char close = '}') {
        bool quoted{};
        unsigned depth{};
        for (auto i = text.size(); i--;) {
            if (text[i] == '"') {
                auto j = i;
                while (j && text[j-1] == '\\') --j;
                if (!((i-j) & 1)) quoted = !quoted;
            }
            if (quoted) continue;
            if (text[i] == close) ++depth;
            if (text[i] == open) {
                if (!depth) return text.substr(i);
                --depth;
            }
        }
        return {};
    }
    static View key(View text) {
        text = trim(text);
        if (!text.ends_with(':')) return {};
        text = trim(text.substr(0, text.size() - 1));
        if (!text.ends_with('"') || text.size() < 2) return {};
        text.remove_suffix(1);
        auto at = text.rfind('"');
        return at == text.npos ? View{} : text.substr(at + 1);
    }
    static View parent(View text) {
        text = trim(text);
        if (text.ends_with(',')) {
            auto list = object(text, '[', ']');
            if (list.empty()) return {};
            text = text.substr(0, text.size() - list.size() + 1);
        }
        if (!text.ends_with('[')) return {};
        return key(text.substr(0, text.size() - 1));
    }
    static View token(View& text) {
        auto start = text;
        for (std::size_t i = 0; i < text.size(); ++i) {
            if (text[i] == '\\') ++i;
            else if (text[i] == '"') {
                text.remove_prefix(i + 1);
                return start.substr(0, i);
            }
        }
        text = {};
        return {};
    }
    static View property(View text, View name, unsigned depth) {
        while (!text.empty()) {
            const auto ch = text.front();
            text.remove_prefix(1);
            if (ch == '{') ++depth;
            else if (ch == '}') {
                if (!depth) break;
                --depth;
            } else if (ch == '"') {
                const auto label = token(text);
                if (depth || label != name) continue;
                auto pos = text.find_first_not_of(" \r\n\t");
                if (pos == text.npos || text[pos] != ':') continue;
                pos = text.find_first_not_of(" \r\n\t", pos + 1);
                if (pos == text.npos || text[pos] != '"') continue;
                text.remove_prefix(pos + 1);
                return token(text);
            }
        }
        return {};
    }
    View lookup(View block, View name, unsigned nested = 0) const {
        if (block.empty()) return {};
        auto value = property(block.substr(1), name, 0);
        return !value.empty() ? value : property(after_, name, nested);
    }
    bool named(const Record& record, bool member, View value, auto&& emit) const {
        if (member) {
            if (&record == &panels().root && !dollar_) emit("type", "Widget type");
            for (const auto& [name, spec] : record.fields) {
                if (!dollar_) emit(name, spec.hint);
                else if (name.starts_with('$')) emit(View(name).substr(1), spec.hint);
            }
            return true;
        }
        return suggest(record.field(value), emit);
    }
    bool suggest(const Field* spec, auto&& emit) const {
        if (!spec || quoted_ != (spec->kind == Kind::String)) return false;
        if (spec->kind == Kind::Boolean || spec->kind == Kind::Flag) {
            emit("false", spec->hint);
            emit("true", spec->hint);
        }
        for (const auto& item : spec->suggestions) emit(item, spec->hint);
        return !spec->suggestions.empty() || spec->kind == Kind::Boolean || spec->kind == Kind::Flag;
    }

  public:
    static constexpr std::size_t limit = 8192;
    Cursor(View before, View suffix) {
        before_ = before.substr(before.size() > limit ? before.size() - limit : 0);
        after_ = suffix.substr(0, limit);
        dollar_ = before_.ends_with("\"$");
        if (dollar_) before_.remove_suffix(1);
        quoted_ = before_.ends_with('"');
        if (quoted_) {
            before_.remove_suffix(1);
            token(after_);
        }
        before_ = trim(before_);
    }
    bool offer(Format format, const Records& records, auto&& emit, CodeKind* kind = nullptr) const {
        const auto block = object(before_);
        if (block.empty()) return false;
        const auto outer = before_.substr(0, before_.size() - block.size());
        const auto value = key(before_);
        const bool member = quoted_ && (before_.ends_with('{') || before_.ends_with(','));
        const bool widget = format == Format::Widgets || format == Format::Layout;
        if (kind) *kind = member ? CodeKind::Property : CodeKind::Value;
        const auto context = parent(outer);
        if (format == Format::Layout && context.empty()) {
            const auto name = key(outer);
            if (!name.empty()) {
                if (name == "$style") return false;
                const auto level = object(outer);
                if (!level.empty() && !trim(outer.substr(0, outer.size() - level.size())).empty()) return false;
                return named(panels().panel(lookup(block, "type")), member, value, emit);
            }
            if (trim(outer).empty() && value != "type" && lookup(block, "type").empty())
                return named(panels().root, member, value, emit);
        }
        const bool field = !widget && context == "fields";
        if (!widget && !field && context != "components") return false;
        if (widget && context != "children" && !trim(outer).empty()) return false;
        if (value == "type" && quoted_ && !field) {
            if (kind) *kind = widget ? CodeKind::Widget : CodeKind::Component;
            for (const auto& [name, record] : records) emit(name, record.name);
            return !records.empty();
        }
        const auto type = field ? lookup(object(outer), "type", 1) : lookup(block, "type");
        const auto* record = find(records, type);
        if (member) {
            if (widget) {
                if (!record) return false;
                emit("type", "Widget type");
                for (const auto& [name, spec] : record->fields) emit(name, spec.hint);
            } else if (field) {
                emit("name", "Component property name");
                emit("value", "Component property value");
            } else {
                emit("type", "Component type");
                emit("fields", "Component properties");
                emit("material", "UI material");
            }
            return true;
        }
        if (!record) return false;
        if (field && value == "name" && quoted_) {
            if (kind) *kind = CodeKind::Field;
            for (const auto& [name, spec] : record->fields) emit(name, spec.hint);
            return true;
        }
        if (!widget && (!field || value != "value")) return false;
        return suggest(record->field(widget ? value : lookup(block, "name")), emit);
    }
};
}
