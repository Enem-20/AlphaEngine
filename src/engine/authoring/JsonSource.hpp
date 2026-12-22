#pragma once

#include <Alpha/Json/Json.hpp>
#include <algorithm>

namespace Alpha::Engine::Authoring {
class JsonSource {
  public:
    struct Range {
        std::size_t begin{}, end{};
        bool contains(std::size_t offset) const { return begin <= offset && offset < end; }
    };
    struct Span {
        Range range;
        std::vector<Span> children;
        std::string key;
        const Span& field(std::string_view name) const {
            static const Span empty;
            auto i = std::ranges::find(children, name, &Span::key);
            return i == children.end() ? empty : *i;
        }
    };

    static Alpha::Json::Result<Span> parse(std::string_view source, Alpha::Json::Value& value) {
        auto doc = Alpha::Json::Codec{}.parse(source);
        if (!doc) return std::unexpected(doc.error());
        value = std::move(*doc);
        std::size_t pos{};
        return locate(source, pos);
    }

  private:
    static Span locate(std::string_view source, std::size_t& pos) {
        auto skip = [&] { pos = source.find_first_not_of(" \n\t\r", pos); };
        skip();
        Span span;
        span.range.begin = pos;
        char kind = source[pos++];
        if (kind == '{' || kind == '[') {
            skip();
            while (source[pos] != '}' && source[pos] != ']') {
                std::string key;
                if (kind == '{') {
                    auto name = locate(source, pos).range;
                    auto raw = source.substr(name.begin, name.end - name.begin);
                    if (raw.contains('\\')) {
                        auto decoded = Alpha::Json::Codec{}.parse(raw);
                        if (decoded && decoded->getIf<std::string>()) key = *decoded->getIf<std::string>();
                    } else
                        key = raw.substr(1, raw.size() - 2);
                    skip();
                    ++pos;
                }
                auto& child = span.children.emplace_back(locate(source, pos));
                child.key = std::move(key);
                skip();
                if (source[pos] != ',') break;
                ++pos;
                skip();
            }
            ++pos;
        } else if (kind == '"') {
            while (source[pos] != '"') {
                if (source[pos] == '\\') ++pos;
                ++pos;
            }
            ++pos;
        } else {
            pos = source.find_first_of(",}] \r\n\t", pos);
            if (pos == source.npos) pos = source.size();
        }
        span.range.end = pos;
        return span;
    }
};
}
