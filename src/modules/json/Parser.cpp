#include <Alpha/Json/Json.hpp>
#include <Alpha/Json/Decimal.hpp>
#include <Alpha/Json/Utf8.hpp>

#include <cstdint>
#include <utility>

namespace Alpha::Json {
    namespace {
        class Parser {
        public:
            explicit Parser(std::string_view input, std::string_view member = {},
                            std::vector<std::string>* keys = nullptr)
                : _input(input), _member(member), _keys(keys) {}

            Result<Value> parse() {
                auto result = value(0);
                if (!result) return result;
                whitespace();
                if (_pos != _input.size()) return failure("Unexpected trailing input");
                return result;
            }

        private:
            std::string_view _input;
            std::string_view _member;
            std::vector<std::string>* _keys;
            std::size_t _pos = 0;

            std::unexpected<std::string> failure(std::string_view message) const {
                return std::unexpected(std::string(message) + " at byte " + std::to_string(_pos));
            }

            char peek() const {
                return _pos < _input.size() ? _input[_pos] : '\0';
            }

            void whitespace() {
                while (peek() == ' ' || peek() == '\t' || peek() == '\r' || peek() == '\n') ++_pos;
            }

            bool take(char c) {
                if (peek() != c) return false;
                ++_pos;
                return true;
            }

            Result<Value> value(std::size_t depth, bool ordered = false) {
                whitespace();
                if (depth >= maxDepth && (peek() == '{' || peek() == '['))
                    return failure("Maximum JSON nesting depth exceeded");
                if (take('{')) return object(depth + 1, ordered);
                if (take('[')) return array(depth + 1);
                if (peek() == '"') return string();
                if (peek() == '-' || digit()) return number();
                if (_input.substr(_pos, 4) == "null") { _pos += 4; return nullptr; }
                if (_input.substr(_pos, 4) == "true") { _pos += 4; return true; }
                if (_input.substr(_pos, 5) == "false") { _pos += 5; return false; }
                return failure("Expected a JSON value");
            }

            Result<Value> object(std::size_t depth, bool ordered) {
                Object result;
                whitespace();
                if (take('}')) return result;
                do {
                    whitespace();
                    auto key = string();
                    if (!key) return std::unexpected(key.error());
                    whitespace();
                    if (!take(':')) return failure("Expected ':' after object key");
                    if (ordered) _keys->push_back(*key);
                    auto item = value(depth, _keys && depth == 1 && *key == _member);
                    if (!item) return item;
                    if (!result.emplace(std::move(*key), std::move(*item)).second)
                        return failure("Duplicate object key");
                    whitespace();
                } while (take(','));
                if (!take('}')) return failure("Expected ',' or '}'");
                return result;
            }

            Result<Value> array(std::size_t depth) {
                Array result;
                whitespace();
                if (take(']')) return result;
                do {
                    auto item = value(depth);
                    if (!item) return item;
                    result.push_back(std::move(*item));
                    whitespace();
                } while (take(','));
                if (!take(']')) return failure("Expected ',' or ']'");
                return result;
            }

            bool digit() const {
                return peek() >= '0' && peek() <= '9';
            }

            bool digits() {
                if (!digit()) return false;
                do { ++_pos; } while (digit());
                return true;
            }

            template<class T>
            Result<Value> convert(const char* begin) const {
                const char* end = _input.data() + _pos;
                T number;
                auto [ptr, error] = detail::from_chars(begin, end, number);
                if (error != std::errc{} || ptr != end) return failure("Number out of range");
                return number;
            }

            Result<Value> number() {
                const char* begin = _input.data() + _pos;
                const bool negative = take('-');
                if (take('0')) {
                    if (digit()) return failure("Leading zero in number");
                } else if (!digits()) {
                    return failure("Expected integer digits");
                }
                const bool fraction = take('.');
                if (fraction && !digits()) return failure("Expected fractional digits");
                const bool exponent = take('e') || take('E');
                if (exponent) {
                    if (!take('+')) take('-');
                    if (!digits()) return failure("Expected exponent digits");
                }
                if (fraction || exponent) return convert<double>(begin);
                if (negative) return convert<std::int64_t>(begin);
                return convert<std::uint64_t>(begin);
            }

            Result<unsigned> hex4() {
                unsigned result = 0;
                for (int i = 0; i < 4; ++i) {
                    if (_pos == _input.size()) return failure("Incomplete Unicode escape");
                    char c = _input[_pos++];
                    result <<= 4;
                    if (c >= '0' && c <= '9') result += c - '0';
                    else if (c >= 'a' && c <= 'f') result += c - 'a' + 10;
                    else if (c >= 'A' && c <= 'F') result += c - 'A' + 10;
                    else return failure("Invalid Unicode escape");
                }
                return result;
            }

            static void appendUtf8(std::string& text, unsigned code) {
                if (code <= 0x7f) text += static_cast<char>(code);
                else if (code <= 0x7ff) {
                    text += static_cast<char>(0xc0 | (code >> 6));
                    text += static_cast<char>(0x80 | (code & 0x3f));
                } else if (code <= 0xffff) {
                    text += static_cast<char>(0xe0 | (code >> 12));
                    text += static_cast<char>(0x80 | ((code >> 6) & 0x3f));
                    text += static_cast<char>(0x80 | (code & 0x3f));
                } else {
                    text += static_cast<char>(0xf0 | (code >> 18));
                    text += static_cast<char>(0x80 | ((code >> 12) & 0x3f));
                    text += static_cast<char>(0x80 | ((code >> 6) & 0x3f));
                    text += static_cast<char>(0x80 | (code & 0x3f));
                }
            }

            Result<std::string> string() {
                if (!take('"')) return failure("Expected a string");
                std::string result;
                while (_pos < _input.size()) {
                    const auto c = static_cast<unsigned char>(peek());
                    if (c < 0x20) return failure("Unescaped control character");
                    if (c >= 0x80) {
                        const auto start = _pos;
                        if (!consumeUtf8(_input, _pos)) return failure("Invalid UTF-8");
                        result.append(_input.substr(start, _pos - start));
                        continue;
                    }
                    ++_pos;
                    if (c == '"') return result;
                    if (c != '\\') {
                        result += static_cast<char>(c);
                        continue;
                    }
                    if (_pos == _input.size()) return failure("Incomplete escape");
                    switch (_input[_pos++]) {
                        case '"': result += '"'; break;
                        case '\\': result += '\\'; break;
                        case '/': result += '/'; break;
                        case 'b': result += '\b'; break;
                        case 'f': result += '\f'; break;
                        case 'n': result += '\n'; break;
                        case 'r': result += '\r'; break;
                        case 't': result += '\t'; break;
                        case 'u': {
                            auto code = hex4();
                            if (!code) return std::unexpected(code.error());
                            if (*code >= 0xd800 && *code <= 0xdbff) {
                                if (!take('\\') || !take('u')) return failure("Expected a low surrogate");
                                auto low = hex4();
                                if (!low) return std::unexpected(low.error());
                                if (*low < 0xdc00 || *low > 0xdfff) return failure("Invalid low surrogate");
                                *code = 0x10000 + ((*code - 0xd800) << 10) + (*low - 0xdc00);
                            } else if (*code >= 0xdc00 && *code <= 0xdfff) {
                                return failure("Unexpected low surrogate");
                            }
                            appendUtf8(result, *code);
                            break;
                        }
                        default: return failure("Invalid escape");
                    }
                }
                return failure("Unterminated string");
            }
        };
    }

    Result<Value> Codec::parseWithOrder(std::string_view input, std::string_view member,
                                        std::vector<std::string>& keys) const {
        keys.clear();
        return Parser(input, member, &keys).parse();
    }

    Result<Value> Codec::parse(std::string_view input) const {
        return Parser(input).parse();
    }
}
