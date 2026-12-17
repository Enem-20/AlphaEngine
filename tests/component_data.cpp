#include "Check.hpp"
#include <Alpha/Engine/GameObject.hpp>
#include <Alpha/Contracts/Rectangle.hpp>
#if ALPHA_TEST_UI
#  include <Alpha/Engine/UI.hpp>
#endif

using namespace Alpha::Engine;

namespace game {
struct Inventory {
#if !ALPHA_HAS_STATIC_REFLECTION
    static constexpr auto type = "game::Inventory";
#endif
    std::vector<std::string> items;
};
}

void populate(GameObject& player) {
    MUST(player.addComponent(game::Inventory{{"key", "coin"}}));
    MUST(player.addComponent(Rectangle{12, 34}));
#if ALPHA_TEST_UI
    MUST(player.addComponent(UI::Text{"level 2"}));
#endif
}

void checkPlayer(GameObject& player) {
    auto* inventory = player.getComponent<game::Inventory>();
    CHECK(inventory && inventory->items.size() == 2 && inventory->items[1] == "coin");
    auto* rectangle = player.getComponent<Rectangle>();
    CHECK(rectangle && rectangle->height == 34);
#if ALPHA_TEST_UI
    auto* label = player.getComponent<UI::Text>();
    CHECK(label && label->text == "level 2");
#endif
}
