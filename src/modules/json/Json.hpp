#ifndef ALPHA_JSON_HPP
#define ALPHA_JSON_HPP

#ifndef ALPHA_JSON_EXPORT_HPP
#define ALPHA_JSON_EXPORT_HPP

#if defined(ALPHA_JSON_STATIC)

#    define ALPHA_JSON_API

#elif defined(_WIN32) && defined(ALPHA_JSON_SHARED)

#    if defined(AlphaJson_EXPORTS)
#        define ALPHA_JSON_API __declspec(dllexport)
#    else
#        define ALPHA_JSON_API __declspec(dllimport)
#    endif

#elif defined(ALPHA_JSON_SHARED) && \
      (defined(__GNUC__) || defined(__clang__))

#    define ALPHA_JSON_API __attribute__((visibility("default")))

#else

#    define ALPHA_JSON_API

#endif

#endif

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <limits>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace Alpha::Json {
    template<class T>
    using Result = std::expected<T, std::string>;

    inline constexpr std::size_t maxDepth = 128;
    struct Value;
    using Array = std::vector<Value>;
    using Object = std::map<std::string, Value, std::less<>>;

    struct Value {
        using Storage = std::variant<std::nullptr_t, bool, std::int64_t, std::uint64_t,
                                     double, std::string, Array, Object>;
        Storage data = nullptr;

        Value() = default;
        Value(std::nullptr_t) {}
        Value(double value) : data(value) {}
        Value(const char* value) { if (value) data = std::string(value); }
        Value(std::string value) : data(std::move(value)) {}
        Value(std::string_view value) : data(std::string(value)) {}
        Value(Array value) : data(std::move(value)) {}
        Value(Object value) : data(std::move(value)) {}

        template<std::integral T> requires (sizeof(T) <= sizeof(std::uint64_t))
        Value(T value) {
            if constexpr (std::same_as<T, bool>) {
                data = value;
            } else if constexpr (std::unsigned_integral<T> && sizeof(T) == sizeof(std::uint64_t)) {
                if (value > std::numeric_limits<std::int64_t>::max()) data = static_cast<std::uint64_t>(value);
                else data = static_cast<std::int64_t>(value);
            } else {
                data = static_cast<std::int64_t>(value);
            }
        }

        template<class T> T* getIf() noexcept { return std::get_if<T>(&data); }
        template<class T> const T* getIf() const noexcept { return std::get_if<T>(&data); }

        [[nodiscard]] const Value* find(std::string_view key) const {
            auto* object = getIf<Object>();
            if (!object) return nullptr;
            auto it = object->find(key);
            return it == object->end() ? nullptr : &it->second;
        }

        bool operator==(const Value&) const = default;
    };

    template<class T>
    concept ParsesJson = requires(const T& codec, std::string_view text) {
        { codec.parse(text) } -> std::same_as<Result<Value>>;
    };

    template<class T>
    concept SerializesJson = requires(const T& codec, const Value& value) {
        { codec.serialize(value) } -> std::same_as<Result<std::string>>;
    };

    class Codec final {
    public:
        [[nodiscard]] ALPHA_JSON_API Result<Value> parse(std::string_view input) const;
        // Capture the declaration order of a named top-level object's keys.
        [[nodiscard]] ALPHA_JSON_API Result<Value> parseWithOrder(std::string_view input,
            std::string_view member, std::vector<std::string>& keys) const;
        [[nodiscard]] ALPHA_JSON_API Result<std::string> serialize(const Value& value) const;
    };
}

#endif
