#pragma once
#include "Project.hpp"

namespace Editor {
// The scene itself stays platform-neutral. Only the project manifest selects
// which authored data is built for the cartridge.
struct MegaDriveProfile {
    using Names = std::vector<std::string>;
    enum class Support { Core, Shared, Baked, Omitted, Unmapped, Unsupported };
    std::filesystem::path scene;
    Names components, systems, baked, actors, omitted;
    unsigned capacity{};
    bool adapter{}, legacy{};
    std::string error;

    static std::optional<MegaDriveProfile> read(const EditorProject& project);
    Support support(std::string_view type) const;
};

struct MegaDriveReport {
    enum class Level { Note, Warning, Error };
    struct Finding {
        int index;
        Level level;
        std::string message;
    };
    std::vector<Finding> findings;
    unsigned actors{}, shared{}, excluded{}, omitted{}, errors{}, warnings{};
    bool otherScene{};

    static MegaDriveReport inspect(const MegaDriveProfile&, const Scene&, const std::filesystem::path&);
};
}
