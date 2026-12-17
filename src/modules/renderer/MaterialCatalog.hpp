#pragma once

#include "RenderTypes.hpp"
#include <map>

namespace Alpha::Engine::Render {

class MaterialCatalog {
    struct Rule {
        Material selection;
        Asset<Material> file;
        std::string diagnostic;
    };
    std::map<std::string, Rule, std::less<>> rules_;
    std::multimap<std::string, const Rule*, std::less<>> index_;
    std::uint64_t revision_{}, checked_{};

    bool read(std::string_view bytes, std::uint64_t revision);
public:
    void refresh(const ResourceAccess&);
    Result<const Material*> match(ComponentReader) const;
};

}
