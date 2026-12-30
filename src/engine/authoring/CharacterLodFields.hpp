#pragma once

#include <Alpha/Engine/Authoring/AssetPaths.hpp>
#include <Alpha/Engine/CharacterLod.hpp>
#include <Alpha/Engine/Levels/Components.hpp>
#include <optional>

namespace Alpha::Engine::Authoring {
inline constexpr auto characterLodHint =
    "Use 0 < reducedDistance < impostorDistance, 0 < impostorScreen < reducedScreen <= 1, "
    "transition 0 to 0.5, positive dimensions and an optional materials/*.mat";
// Validate the same typed values for both scene edits and live preview.
inline std::optional<CharacterLod> characterLodFields(const auto& fields) {
    CharacterLod lod;
    std::size_t matched{};
    CharacterLod::editorFields(lod,[&](std::string_view name,auto& value) {
        for (const auto& field : fields) {
            if (name!=field.name) continue;
            if constexpr (std::is_array_v<std::remove_reference_t<decltype(value)>>) {
                if (!field.text || field.text->size()>=sizeof(value) || !materialPath(*field.text)) return;
                field.text->copy(value,sizeof(value));
            } else if (field.text || !Levels::assign(value,field.value)) return;
            ++matched;
            break;
        }
    });
    if (matched!=fields.size() || !lod.valid()) return {};
    return lod;
}
}
