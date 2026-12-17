#include <Alpha/Json/Json.hpp>
#include <Alpha/Json/Utf8.hpp>

#include <charconv>
#include <cmath>

namespace Alpha::Json {
    namespace {
        Result<void> writeString(std::string& out, std::string_view text) {
            constexpr char hex[] = "0123456789abcdef";
            out += '"';
            for (std::size_t pos = 0; pos < text.size();) {
                const unsigned char c = text[pos];
                if (c >= 0x80) {
                    const auto start = pos;
                    if (!consumeUtf8(text, pos)) return std::unexpected("Invalid UTF-8 in JSON string");
                    out.append(text.substr(start, pos - start));
                    continue;
                }
                ++pos;
                switch (c) {
                    case '"': out += "\\\""; break;
                    case '\\': out += "\\\\"; break;
                    case '\b': out += "\\b"; break;
                    case '\f': out += "\\f"; break;
                    case '\n': out += "\\n"; break;
                    case '\r': out += "\\r"; break;
                    case '\t': out += "\\t"; break;
                    default:
                        if (c < 0x20) {
                            out += "\\u00";
                            out += hex[c >> 4];
                            out += hex[c & 0x0f];
                        } else {
                            out += static_cast<char>(c);
                        }
                }
            }
            out += '"';
            return {};
        }

        Result<void> write(std::string& out, const Value& value, std::size_t depth) {
            return std::visit([&]<class T>(const T& item) -> Result<void> {
                if constexpr (std::same_as<T, std::nullptr_t>) {
                    out += "null";
                } else if constexpr (std::same_as<T, bool>) {
                    out += item ? "true" : "false";
                } else if constexpr (std::same_as<T, std::string>) {
                    return writeString(out, item);
                } else if constexpr (std::same_as<T, Array> || std::same_as<T, Object>) {
                    if (depth >= maxDepth) return std::unexpected("Maximum JSON nesting depth exceeded");
                    constexpr bool object = std::same_as<T, Object>;
                    out += object ? '{' : '[';
                    bool first = true;
                    for (const auto& entry : item) {
                        if (!first) out += ',';
                        first = false;
                        if constexpr (object) {
                            if (auto key = writeString(out, entry.first); !key) return key;
                            out += ':';
                            if (auto r = write(out, entry.second, depth + 1); !r) return r;
                        } else {
                            if (auto r = write(out, entry, depth + 1); !r) return r;
                        }
                    }
                    out += object ? '}' : ']';
                } else {
                    if constexpr (std::same_as<T, double>) {
                        if (!std::isfinite(item)) return std::unexpected("Non-finite JSON number");
                    }
                    char buffer[64];
                    auto [end, error] = std::to_chars(buffer, buffer + sizeof(buffer), item);
                    if (error != std::errc{}) return std::unexpected("Cannot serialize JSON number");
                    std::string_view number(buffer, end);
                    out += number;
                    if constexpr (std::same_as<T, double>) {
                        if (number.find_first_of(".eE") == std::string_view::npos) out += ".0";
                    }
                }
                return {};
            }, value.data);
        }
    }

    Result<std::string> Codec::serialize(const Value& value) const {
        std::string out;
        if (auto result = write(out, value, 0); !result) return std::unexpected(result.error());
        return out;
    }
}
