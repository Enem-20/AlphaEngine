#pragma once
#include "CodeDocument.hpp"
#include "LspTypes.hpp"
#include <Alpha/Engine/PortableLua.hpp>
#include <Alpha/Json/Json.hpp>
#include <charconv>
#include <chrono>

namespace Editor {
struct BuildLocation {
    std::string_view path, message;
    unsigned line{}, column{1};

    static BuildLocation parse(std::string_view text) {
        auto end = text.data() + text.size();
        for (auto pos = text.find_first_of(":("); pos != text.npos; pos = text.find_first_of(":(", pos + 1)) {
            BuildLocation result;
            bool pair = text[pos] == '(';
            auto [last, ec] = std::from_chars(text.data() + pos + 1, end, result.line);
            if (ec != std::errc{} || !result.line || last == end) continue;
            if (*last == (pair ? ',' : ':')) {
                auto col = std::from_chars(last + 1, end, result.column);
                if (col.ec == std::errc{}) last = col.ptr;
            }
            if (last == end || *last != (pair ? ')' : ':')) continue;
            ++last;
            while (last < end && (*last == ' ' || *last == ':')) ++last;
            result.message = std::string_view(last, end);
            result.path = text.substr(0, pos);
            return result;
        }
        return {};
    }
};

class CodeDiagnostics {
    using Clock = std::chrono::steady_clock;
    Clock::time_point due_{};
    unsigned revision_{}, schemaRevision_{}, column_{};
    bool pending_{};
    int row_{-1};
    std::string message_;

    void locate(const CodeDocument& d, std::size_t offset) {
        offset = std::min(offset, d.text.size());
        row_ = d.row(offset);
        const auto first = d.lineStart(row_);
        column_ = lspPosition(std::string_view(d.text).substr(first), offset - first).character;
    }
    void check(const CodeDocument& d) {
        auto ext = d.path.extension();
        if (ext != ".lua" && ext != ".json" && ext != ".mat") return;
        if (d.text.size() > 1024 * 1024) {
            message_ = "Live check paused above 1 MiB";
            return;
        }
        if (ext == ".lua") {
            auto result = PortableLua::checkSyntax(d.text.data(), d.text.size());
            if (result) return;
            message_ = result.error();
            if (!message_.starts_with("source:")) return;
            int line{};
            auto [pos, ec] = std::from_chars(message_.data() + 7, message_.data() + message_.size(), line);
            if (ec == std::errc{} && line > 0) {
                row_ = line - 1;
                message_.erase(0, pos - message_.data() + 1);
            }
        } else {
            auto result = Alpha::Json::Codec{}.parse(d.text);
            if (result) {
                if (auto issue = SchemaCatalog::shared().validate(d.path, d.text, *result)) {
                    locate(d, issue->offset);
                    message_ = std::move(issue->message);
                }
                return;
            }
            message_ = result.error();
            auto pos = message_.rfind(" at byte ");
            if (pos == message_.npos) return;
            std::size_t offset{};
            if (std::from_chars(message_.data() + pos + 9, message_.data() + message_.size(), offset).ec ==
                std::errc{}) {
                locate(d, offset);
                message_.resize(pos);
            }
        }
    }

  public:
    void update(const CodeDocument& d, bool force = false) {
        auto now = Clock::now();
        const auto schema = d.isJson() ? SchemaCatalog::shared().revision() : 0;
        if (revision_ != d.history().head() || schemaRevision_ != schema) {
            schemaRevision_ = schema;
            column_ = 0;
            revision_ = d.history().head();
            message_.clear();
            row_ = -1;
            due_ = now + std::chrono::milliseconds(250);
            pending_ = true;
        }
        if (pending_ && (force || now >= due_)) {
            pending_ = false;
            check(d);
        }
    }
    void build(const CodeDocument& d, int row, std::string_view message) {
        revision_ = d.history().head();
        pending_ = false;
        schemaRevision_ = d.isJson() ? SchemaCatalog::shared().revision() : 0;
        column_ = 0;
        row_ = row;
        message_ = message;
    }
    unsigned column() const { return column_; }
    int row() const { return row_; }
    const std::string& message() const { return message_; }
};
}
