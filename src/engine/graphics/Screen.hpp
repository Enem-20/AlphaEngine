#pragma once

#if ALPHA_UI_DOCUMENTS
#include <Alpha/Engine/UILayout.hpp>
#include <array>
#include <span>
#include <variant>

namespace Alpha::Engine::UI {

namespace screen {
using Scalar = std::variant<double, std::int64_t, std::uint64_t, bool, std::string_view>;

struct Member {
    std::string_view name;
    Scalar (*read)(const void*){};
    void (*write)(void*, double){};
    Status (*click)(void*){};
};

#if ALPHA_HAS_STATIC_REFLECTION
template<class T> consteval auto describe() {
    using namespace std::meta;
    static constexpr auto members = std::define_static_array(members_of(^^T, access_context::unprivileged()));
    struct Table { std::array<Member, members.size()> entries{}; std::size_t count{}; } table;
    template for (constexpr auto m : members) {
        if constexpr (has_identifier(m) && is_nonstatic_data_member(m) && !is_bit_field(m)) {
            using Field = [:type_of(m):];
            using U = std::remove_cv_t<Field>;
            if constexpr (!std::is_volatile_v<Field> && (std::is_arithmetic_v<U> ||
                           std::same_as<U, std::string> || std::same_as<U, std::string_view>)) {
                Member field{std::define_static_string(identifier_of(m))};
                field.read = [](const void* ptr) -> Scalar {
                    const auto& v = static_cast<const T*>(ptr)->[:m:];
                    if constexpr (std::same_as<U, bool>) return v;
                    else if constexpr (std::floating_point<U>) return double(v);
                    else if constexpr (std::signed_integral<U>) return std::int64_t(v);
                    else if constexpr (std::unsigned_integral<U>) return std::uint64_t(v);
                    else return std::string_view(v);
                };
                if constexpr (std::floating_point<U> && !std::is_const_v<Field>)
                    field.write = [](void* ptr, double value) { static_cast<T*>(ptr)->[:m:] = U(value); };
                table.entries[table.count++] = field;
            }
        } else if constexpr (is_function(m) && has_identifier(m) && is_public(m) &&
                             !is_deleted(m) && !is_static_member(m) && !is_rvalue_reference_qualified(m) &&
                             !display_string_of(m).contains("consteval ") && parameters_of(m).empty()) {
            using Return = [:return_type_of(m):];
            if constexpr (std::same_as<Return, void> || std::same_as<Return, Status>) {
                Member action{std::define_static_string(identifier_of(m))};
                action.click = [](void* ptr) -> Status {
                    if constexpr (std::is_void_v<Return>) {
                        static_cast<T*>(ptr)->[:m:]();
                        return {};
                    } else return static_cast<T*>(ptr)->[:m:]();
                };
                table.entries[table.count++] = action;
            }
        }
    }
    return table;
}
#endif
struct Empty {};
}

class ALPHA_API Page {
    template<class> friend class Screen;
    struct State;
    std::unique_ptr<State> state_;
    explicit Page(std::unique_ptr<State> state);
    static Result<Page> open(Runtime&, std::string, std::span<const screen::Member>, void*);
    [[nodiscard]] Status update(void* model);
    [[nodiscard]] Status destroy();
    View& view() const;
public:
    Page(Page&&) noexcept;
    ~Page();
};

template<class Model> class Screen {
    Page page_;
    Screen(Page page, Model initial) : page_(std::move(page)), model(std::move(initial)) {}
public:
    Model model;
#if ALPHA_HAS_STATIC_REFLECTION
    [[nodiscard]] static Result<Screen> open(Runtime& game, std::string path, Model&& initial) {
        static constexpr auto members = screen::describe<Model>();
        auto page = Page::open(game, std::move(path), std::span(members.entries).first(members.count), &initial);
        if (!page) return std::unexpected(std::move(page).error());
        return Screen(std::move(*page), std::move(initial));
    }
#else
    [[nodiscard]] static Result<Screen> open(Runtime& game, std::string path, Model&& initial);
#endif
    View& view() const { return page_.view(); }
    [[nodiscard]] Status update() { return page_.update(&model); }
    [[nodiscard]] Status show(bool visible) { return view().show(visible); }
    [[nodiscard]] Status destroy() { return page_.destroy(); }
};

template<class Model = screen::Empty>
[[nodiscard]] Result<Screen<Model>> load(Runtime& game, std::string path, Model initial = {}) {
    return Screen<Model>::open(game, std::move(path), std::move(initial));
}

}
#endif
