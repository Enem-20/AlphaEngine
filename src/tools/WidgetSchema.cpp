#include <Alpha/Engine/WidgetSchema.hpp>
#include <array>

namespace {
using namespace Alpha::Engine::UI;
struct Schema {
    std::array<char, 32768> bytes{};
    unsigned offset{1};
    unsigned count{};

    constexpr void append(std::string_view value) {
        for (char c : value) bytes[offset++] = c;
    }
    constexpr void number(unsigned n) {
        if (n >= 10) number(n / 10);
        bytes[offset++] = char('0' + n % 10);
    }
    template<class T>
    constexpr void widget(std::string_view name) {
        WidgetSchema::properties<T>([&]<std::meta::info field> {
            using U = Alpha::Engine::binary::FieldType<field>;
            append("ALPHA_WIDGET:");
            append(name);
            append(":");
            append(std::meta::identifier_of(field));
            append(":");
            if constexpr (WidgetSchema::color(field)) append("color");
            else if constexpr (std::is_same_v<U, bool>) append("bool");
            else if constexpr (std::is_integral_v<U>) {
                append(std::is_signed_v<U> ? "i" : "u");
                number(sizeof(U)*8);
            } else if constexpr (std::is_floating_point_v<U>) append("float");
            else {
                static_assert(std::is_same_v<std::remove_extent_t<U>, char>);
                append("text");
                number(sizeof(U));
            }
            ++offset;
            ++count;
        });
    }
    consteval Schema() {
        WidgetSchema::eachWidget([&]<class T>(std::string_view name) { widget<T>(name); });
        append("ALPHA_WIDGET_COUNT:");
        number(count);
        ++offset;
    }
};
}
extern "C" constinit const auto alphaWidgetSchema = Schema{}.bytes;
