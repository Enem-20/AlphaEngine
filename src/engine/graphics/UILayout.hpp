#pragma once

#if ALPHA_UI_DOCUMENTS
#include <Alpha/Engine/Panel.hpp>

namespace Alpha::Engine::UI {

struct Link {
    std::string id, text, value, onClick, script;
    float min{0}, max{1};
};

struct Layout {
    Panel panel;
    std::vector<Link> links;
};

[[nodiscard]] ALPHA_API Result<Layout> parseLayout(const Value& document);

}
#endif
