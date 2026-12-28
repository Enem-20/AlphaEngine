#pragma once
#include "LspProtocol.hpp"
#include "../core/Utf8.hpp"
#include <charconv>
#include <limits>

namespace Editor::Lsp {
struct SemanticPacket {
    int id{};
    std::string_view data;

    static std::optional<SemanticPacket> parse(std::string_view packet) {
        constexpr std::size_t envelope = 4096;
        auto first = packet.substr(0, envelope).find('[');
        if (first == packet.npos || !packet.substr(0, first).contains("\"data\"")) return {};
        auto last = packet.rfind(']');
        if (last == packet.npos || last <= first || packet.size() - last > envelope) return {};
        auto header = Codec{}.parse(std::string(packet.substr(0, first + 1)).append(packet.substr(last)));
        if (!header || header->find("method") || header->find("error") ||
            !field(field(*header, "result"), "data").getIf<Array>()) return {};
        auto id = number(field(*header, "id"));
        if (id <= 1) return {};
        return SemanticPacket{id, packet.substr(first + 1, last - first - 1)};
    }
};

class SemanticLegend {
    using Kind = SemanticKind;
    struct Entry {
        std::string_view name;
        Kind kind;
    };
    static constexpr Entry names[]{
        {"namespace", Kind::Namespace}, {"type", Kind::Type}, {"class", Kind::Type}, {"enum", Kind::Type},
        {"interface", Kind::Type}, {"struct", Kind::Type}, {"typeParameter", Kind::TypeParameter},
        {"parameter", Kind::Parameter}, {"variable", Kind::Variable}, {"property", Kind::Property},
        {"enumMember", Kind::EnumMember}, {"event", Kind::Property}, {"function", Kind::Function},
        {"method", Kind::Method}, {"macro", Kind::Macro}, {"keyword", Kind::Keyword},
        {"modifier", Kind::Modifier}, {"comment", Kind::Comment}, {"string", Kind::String},
        {"number", Kind::Number}, {"regexp", Kind::String}, {"operator", Kind::Operator},
        {"decorator", Kind::Decorator}
    };
    std::vector<Kind> kinds_;
    unsigned readonly_{}, declaration_{}, deprecated_{};
    bool full_{};

    static void trim(std::string_view& data) {
        data.remove_prefix(std::min(data.size(), data.find_first_not_of(" \n\t\r")));
    }
    static bool read(std::string_view& data, unsigned& out, bool comma) {
        if (comma) {
            if (!data.starts_with(',')) return false;
            data.remove_prefix(1);
            trim(data);
        }
        const auto first = data.data();
        auto [end, ec] = std::from_chars(first, first + data.size(), out);
        if (ec != std::errc{} || out > std::numeric_limits<int>::max() || (end - first > 1 && *first == '0'))
            return false;
        data.remove_prefix(end - first);
        trim(data);
        return true;
    }
    static bool skip(std::string_view& rest, unsigned units, bool clamp = false) {
        while (units) {
            if (rest.empty() || rest.front() == '\r' || rest.front() == '\n') return clamp;
            char32_t point;
            if (!Utf8::next(rest, point)) return false;
            const unsigned width = point > 0xffff ? 2 : 1;
            if (units < width) return false;
            units -= width;
        }
        return true;
    }

  public:
    static constexpr std::size_t maxSource = 1024 * 1024;
    static Object capabilities() {
        Array types;
        for (const auto& entry : names) types.emplace_back(entry.name);
        return {{"requests", Object{{"range", true}, {"full", true}}},
                {"tokenTypes", std::move(types)},
                {"tokenModifiers", Array{"declaration", "definition", "readonly", "deprecated"}},
                {"formats", Array{"relative"}},
                {"multilineTokenSupport", false},
                {"overlappingTokenSupport", false},
                {"augmentsSyntaxTokens", true}};
    }
    static std::optional<SemanticLegend> parse(const Value& provider) {
        auto enabled = [](const Value& v) { return v.getIf<Object>() || v == Value(true); };
        SemanticLegend legend;
        legend.full_ = enabled(field(provider, "full"));
        if (!legend.full_ && !enabled(field(provider, "range"))) return {};
        const auto& source = field(provider, "legend");
        const auto& types = list(field(source, "tokenTypes"));
        if (types.empty() || types.size() > 65536) return {};
        for (const auto& type : types) {
            auto it = std::ranges::find(names, str(type), &Entry::name);
            legend.kinds_.push_back(it == std::end(names) ? Kind::Unknown : it->kind);
        }
        const auto& modifiers = list(field(source, "tokenModifiers"));
        for (unsigned i = 0; i < modifiers.size() && i < 31; ++i) {
            auto name = str(modifiers[i]);
            if (name == "readonly") legend.readonly_ |= 1u << i;
            if (name == "declaration" || name == "definition") legend.declaration_ |= 1u << i;
            if (name == "deprecated") legend.deprecated_ |= 1u << i;
        }
        return legend;
    }
    bool full() const { return full_; }
    std::vector<SemanticToken> decode(std::string_view source, std::string_view data) const {
        constexpr std::size_t limit = 131072;
        if (source.size() > maxSource || data.size() > 4 * 1024 * 1024) return {};
        std::vector<SemanticToken> tokens;
        tokens.reserve(std::min({source.size(), data.size() / 10, limit}));
        auto rest = source;
        unsigned previous{};
        trim(data);
        for (std::size_t count = 0; !data.empty(); ++count) {
            unsigned line, start, length, type, bits;
            if (count >= limit || !read(data, line, count != 0) || !read(data, start, true) ||
                !read(data, length, true) || !read(data, type, true) || !read(data, bits, true) ||
                !length || type >= kinds_.size()) return {};
            if (line) previous = 0;
            for (; line; --line) {
                auto next = rest.find('\n');
                if (next == rest.npos) return {};
                rest.remove_prefix(next + 1);
            }
            if (start < previous || !skip(rest, start - previous)) return {};
            const auto begin = unsigned(source.size() - rest.size());
            if (!skip(rest, length, true)) return {};
            const auto end = unsigned(source.size() - rest.size());
            if (begin < end && kinds_[type] != Kind::Unknown)
                tokens.push_back({begin, end, kinds_[type], bool(bits & readonly_),
                                  bool(bits & declaration_), bool(bits & deprecated_)});
            previous = length;
        }
        return tokens;
    }
};
}
