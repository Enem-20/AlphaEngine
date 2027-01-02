#pragma once
#include <Alpha/Engine/VersionedSave.hpp>
#include <Alpha/Engine/Document.hpp>

namespace Alpha::Engine::Authoring {
using ProjectSaveCodec = Result<std::string>(*)(std::string_view, std::string_view);

// Registration belongs to the Play module, so the editor never guesses layout,
// constructs a project object itself or retains references into unloaded code.
template<class... Records> requires (sizeof...(Records) > 0)
struct SaveInspector {
    template<class T> static bool matches(std::string_view payload) {
        if (payload.starts_with(binary::archiveHeader<T>())) return true;
        if constexpr (binary::ComponentUpgrade<T>) return matches<typename T::Previous>(payload);
        return false;
    }
    template<class T>
    static Result<std::string> transfer(std::string_view original, std::string_view edited) {
        static_assert(binary::shape<T>() == binary::Shape::value, "Use a value snapshot for inspecting object graphs");
        auto current = deserializeVersioned<T>(original);
        if (!current) return fail(current.error());
        if (edited.empty()) {
            auto value = toValue(*current);
            if (!value) return fail(value.error());
            return Json::Codec{}.serialize(*value);
        }
        auto json = Json::Codec{}.parse(edited);
        if (!json) return fail(json.error());
        auto next = fromValue<T>(*json);
        if (!next) return fail(next.error());
        if constexpr (requires(const T& v) { { T::validateSave(v) } -> std::same_as<Status>; })
            if (auto s = T::validateSave(*next); !s) return fail(s.error());
        return serialize(*next);
    }
    static Result<std::string> edit(std::string_view bytes, std::string_view json = {}) {
        ProjectSaveCodec codec{};
        unsigned count{};
        auto visit = [&]<class T>() {
            if (matches<T>(bytes)) { ++count; codec=&transfer<T>; }
        };
        (visit.template operator()<Records>(),...);
        if (count != 1) return fail(count ? "Ambiguous save type" : "Project does not recognize this save");
        return codec(bytes,json);
    }
};
}
