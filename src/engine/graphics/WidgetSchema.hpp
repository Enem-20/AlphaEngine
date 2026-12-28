#pragma once
#include <Alpha/Engine/GameUI.hpp>
#include <Alpha/Engine/Column.hpp>
#include <cstring>
#include <vector>

#if ALPHA_HAS_STATIC_REFLECTION || ALPHA_DOCUMENT_FORMATS
namespace Alpha::Engine::UI {
template<class T>
struct WidgetPolicy {};

template<> struct WidgetPolicy<Label> {
    static void prepare(Label& label, RectTransform& rect) {
        label.size = 18;
        rect.height = 0;
    }
};

template<int Height>
inline constexpr auto fixedRow = [](auto&, RectTransform& rect) { rect.height = Height; };

template<> struct WidgetPolicy<Button> {
    using Companion = Label;
    static constexpr auto prepare = fixedRow<44>;
    static bool fallback(GameCanvas::Object* object, bool column, bool write, auto&& access) {
        if (auto* label = object->getComponent<Label>()) return access(*label);
        if (!write) {
            static Label defaults;
            return access(defaults);
        }
        Label initial;
        if (column) initial.size = 18;
        if (!access(initial)) return false;
        return object->addComponent(initial) != nullptr;
    }
};

template<> struct WidgetPolicy<ProgressBar> { static constexpr auto prepare = fixedRow<8>; };
template<> struct WidgetPolicy<Slider> { static constexpr auto prepare = fixedRow<26>; };
template<> struct WidgetPolicy<Icon> { static constexpr auto prepare = fixedRow<64>; };
template<> struct WidgetPolicy<Row> { static constexpr auto prepare = fixedRow<32>; };
template<> struct WidgetPolicy<Grid> { static constexpr auto prepare = fixedRow<120>; };
template<> struct WidgetPolicy<Flow> { static constexpr auto prepare = fixedRow<120>; };
template<> struct WidgetPolicy<Group> { static constexpr auto prepare = fixedRow<120>; };
template<> struct WidgetPolicy<Separator> { static constexpr auto prepare = fixedRow<8>; };


struct WidgetSchema {
    struct ColumnStyle {
        float x{}, y{}, width{320}, padding{22}, gap{10};
#if ALPHA_HAS_STATIC_REFLECTION
        [[=colorField]]
#endif
        std::uint32_t background{0x0b192cf0};
        char anchor[12]{"center"};
    };

#if ALPHA_HAS_STATIC_REFLECTION
    template<class T>
    static consteval auto name() {
        if constexpr (std::is_same_v<T, Label>) return std::string_view("Label");
        else if constexpr (std::is_same_v<T, Icon>) return std::string_view("Icon");
        else return std::meta::identifier_of(^^T);
    }

    template<class T>
    static bool matches(const char* type) {
        if constexpr (GameLimits::dynamic)
            if (*type != name<T>().front()) return false;
        return !std::strcmp(std::define_static_string(name<T>()), type);
    }
#else
    template<class T> static bool matches(const char* type);
#endif

    static bool adaptive(GameCanvas::Object& object) {
        return object.getComponent<Row>() || object.getComponent<Grid>() || object.getComponent<Flow>();
    }

    static bool visit(GameCanvas::Object* object, const char* type, bool add, auto&& invoke) {
        if (!type) return object != nullptr;
        if (!object) return false;
        bool result = false;
        GameCanvas::anyType([&]<class T> {
            if (!matches<T>(type)) return false;
            auto* component = add ? object->addComponent<T>() : object->getComponent<T>();
            if constexpr (std::is_same_v<T, RectTransform>) {
                if (add && component && adaptive(*object)) component->width = component->height = 0;
            }
            if (component) result = invoke(*component);
            return true;
        });
        return result;
    }

    template<class T>
    static constexpr bool control = !std::is_same_v<T, Canvas> && !std::is_same_v<T, RectTransform> && !std::is_same_v<T, Brush>;

    template<class T>
    static bool companion(GameCanvas::Object& object) {
        bool found = false;
        GameCanvas::eachType([&]<class Owner> {
            if constexpr (requires { typename WidgetPolicy<Owner>::Companion; })
                if constexpr (std::is_same_v<T, typename WidgetPolicy<Owner>::Companion>)
                    found = found || object.getComponent<Owner>();
        });
        return found;
    }

#if ALPHA_HAS_STATIC_REFLECTION
    static consteval bool color(std::meta::info field) {
        using namespace std::meta;
        for (auto a : annotations_of(field))
            if (is_same_type(remove_cv(type_of(a)), ^^ColorField)) return true;
        return false;
    }

    template<class T>
    static constexpr void fields(auto&& apply) {
        using namespace std::meta;
        static constexpr auto members = std::define_static_array(
            nonstatic_data_members_of(^^T, access_context::unprivileged()));
        template for (constexpr auto field : members) {
            if constexpr (!binary::runtimeField(field) && identifier_of(field) != "parent")
                apply.template operator()<field>();
        }
    }

    template<class T>
    static constexpr void properties(auto&& apply) {
        fields<T>(apply);
        if constexpr (requires { typename WidgetPolicy<T>::Companion; })
            fields<typename WidgetPolicy<T>::Companion>(apply);
        if constexpr (std::is_same_v<T, ColumnStyle>) fields<Canvas>(apply);
        else if constexpr (control<T> || std::is_same_v<T, Brush>) fields<RectTransform>(apply);
        if constexpr (!std::is_same_v<T, Brush>) fields<Brush>(apply);
    }

    static constexpr void eachWidget(auto&& emit) {
        GameCanvas::eachType([&]<class T> { emit.template operator()<T>(name<T>()); });
        emit.template operator()<ColumnStyle>("Column");
    }

    static consteval auto colorFields() {
        std::vector<const char*> result;
        auto add = [&]<std::meta::info field> {
            if constexpr (color(field)) {
                for (auto item : result)
                    if (item == std::meta::identifier_of(field)) return;
                result.push_back(std::define_static_string(std::meta::identifier_of(field)));
            }
        };
        fields<ColumnStyle>(add);
        GameCanvas::eachType([&]<class T> { fields<T>(add); });
        return std::define_static_array(result);
    }

    static bool isColor(const char* key) {
        static constexpr auto names = colorFields();
        for (const char* name : names)
            if (!std::strcmp(key, name)) return true;
        return false;
    }
#endif
};
}
#endif
