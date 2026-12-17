#include "Check.hpp"
#include <Alpha/Engine/Panel.hpp>

using namespace Alpha::Engine;
using namespace Alpha::Engine::UI;

int main() {
    auto game = MUST(Runtime::create({.workers = 2, .headless = true}));
    auto view = MUST(Panel({.anchor=Anchor::TopRight, .width=240, .padding=10, .gap=5})
        .title("Пауза")
        .button("Продолжить", "resume")
        .slider("volume", .75f)
        .progress("hp", .5f)
        .button("Выход")
        .build(game));
    auto* root = view.get<RectTransform>();
    CHECK(root && root->anchorX == 1 && root->anchorY == 0 && root->pivotX == 1);
    CHECK(std::abs(root->height - (20 + 32 * 1.4f + 44 + 26 + 8 + 44 + 4 * 5)) < .001f);
    const auto id = view.object()->id();
    const auto resume = view.object("resume")->id();
    auto* rect = view.get<RectTransform>("resume");
    CHECK(rect && rect->parent == id && rect->relativeWidth == 1 && rect->width == -20);
    CHECK(view.get<Button>("Выход") && !view.clicked("unknown"));
    CHECK_ERROR(view.setText("volume", "wrong type"));
    MUST(view.setText("resume", "Играть"));
    MUST(view.show(false));
    auto* button = view.get<Button>("resume");
    button->hovered = button->pressed = button->focused = button->clicked = true;
    button->normal = 0x123456ff;
    CHECK(view.clicked("resume"));
    auto bytes = MUST(game.serializeGame());
    MUST(game.deserializeGame(bytes));
    CHECK(view.object("resume")->id() == resume);
    button = view.get<Button>("resume");
    CHECK(!button->hovered && !button->pressed && !button->focused && !view.clicked("resume"));
    CHECK(button->normal == 0x123456ff && view.get<Text>("resume")->text == "Играть");
    CHECK(view.get<Slider>("volume")->value == .75f && view.get<ProgressBar>("hp")->value == .5f);
    CHECK(!view.get<Canvas>()->visible);
    MUST(view.show(true));
    MUST(view.destroy());
    CHECK(!game.findObject(id) && !game.findObject(resume));
    CHECK_ERROR(view.show(true));
    CHECK_ERROR(Panel({.width=15, .padding=10}).title("Small").build(game));
    CHECK_ERROR(Panel().button("X").button("X").build(game));
    CHECK_ERROR(Panel().button("").build(game));
}
