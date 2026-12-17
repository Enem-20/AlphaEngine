#include "AlphaComponents.hpp"

namespace {
using namespace Alpha::Engine::detail;
consteval auto components() {
    using namespace std::meta;
    std::vector<info> types;
    for (auto symbol : members_of(^^::, access_context::current())) {
        if (is_type(symbol) && is_class_type(symbol) && !is_type_alias(symbol) &&
            !annotations_of_with_type(symbol, ^^Alpha::Engine::LuaComponent).empty())
            types.push_back(symbol);
    }
    return std::define_static_array(types);
}

[[maybe_unused]] const bool registered = [] {
    template for (constexpr auto type : components()) {
        using T = [:type:];
        static_cast<void>(&ComponentFactory::instance<T>);
    }
    return true;
}();
}
