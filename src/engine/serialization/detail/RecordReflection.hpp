#pragma once

#include <Alpha/Contracts/Reflection.hpp>
#include <type_traits>

class ResourceManager;
namespace Alpha { struct Inject; }

namespace Alpha::Engine {

#if ALPHA_PACKED_GAME
namespace gameplay { class RuntimeResources; }
using gameplay::RuntimeResources;
#else
class RuntimeResources;
#endif
class Shared;

struct Transient {};
inline constexpr Transient transient{};

namespace binary {
// Component codecs opt in to reading one explicit historical layout. An
// unrelated type alias or a conversion that may throw is not a migration.
template<class T> concept ComponentUpgrade = requires(const typename T::Previous& old) {
    { T::upgrade(old) } noexcept;
    requires std::is_same_v<decltype(T::upgrade(old)), T>;
};

#if ALPHA_HAS_STATIC_REFLECTION
template<class T> consteval bool userRecord() {
    if constexpr (!std::is_class_v<T>) return false;
    for (auto scope = ^^T; std::meta::has_parent(scope); ) {
        scope = std::meta::parent_of(scope);
        if (scope == ^^std) return false;
    }
    return true;
}

template<class T> inline constexpr bool reflected =
    userRecord<T>() && !requires(T& value) { T::fields(value); } && !requires(T& value) { value.fields(); };

consteval bool runtimeField(std::meta::info member) {
    using namespace std::meta;
    for (auto annotation : annotations_of(member)) {
        const auto tag = remove_cv(type_of(annotation));
        if (is_same_type(tag, ^^Transient) || is_same_type(tag, ^^Alpha::Inject)) return true;
    }
    auto field = type_of(member);
    if (is_same_type(remove_cvref(field), ^^Shared)) return true;
    if (!is_pointer_type(field)) return false;
    const auto target = remove_cv(remove_pointer(field));
    using Resources = RuntimeResources;
    return is_same_type(target, ^^Resources) || is_same_type(target, ^^::ResourceManager) ||
           is_same_type(target, ^^Shared);
}

template<class T> consteval auto storedMembers() {
    constexpr auto access = std::meta::access_context::unchecked();
    static_assert(std::meta::bases_of(^^T, access).empty(),
                  "Use composition or fields() to specify serialization of base classes");
    std::vector<std::meta::info> result;
    for (auto member : std::meta::nonstatic_data_members_of(^^T, access)) {
        if (runtimeField(member)) continue;
        result.push_back(member);
    }
    return std::define_static_array(result);
}

template<std::meta::info Member> using FieldType = [:std::meta::type_of(Member):];
#endif
}
}
