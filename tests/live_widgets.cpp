#include "Check.hpp"
#include <Alpha/Engine/LiveWidgets.hpp>

using namespace Alpha::Engine;
using namespace Alpha::Engine::UI;

static unsigned mount(WidgetTree& tree, const char* name, float slider, float progress) {
    WidgetTree::Mount mount(tree);
    CHECK(tree.publish(name));
    const auto root = tree.create(Canvas{});
    const auto child = tree.create(RectTransform{.parent=root}, Slider{.value=slider}, ProgressBar{.value=progress});
    CHECK(root && child && tree.name(child, "level") && mount.finish());
    return child;
}

static void migration() {
    GameCanvas ui;
    WidgetTree hud(ui), panel(ui), next(ui);
    const auto level = mount(hud, "hud", .2f, .4f);
    const auto panelLevel = mount(panel, "panel", .6f, .8f);
    CHECK(panel.attach(panel.at(0)->id(), level));
    hud.find(level)->getComponent<Slider>()->value = .9f;
    hud.find(level)->getComponent<ProgressBar>()->value = .7f;
    ui.requestFocus(level);

    LiveWidgets batch(ui);
    batch.replace(hud, next);
    unsigned replacement{};
    MUST(batch.run([&]() -> Status {
        CHECK(!ui.widget("hud") && !ui.findObject(level));
        replacement = mount(next, "hud", .2f, .1f);
        return {};
    }));
    CHECK(!hud.widget("panel", "level") && !hud.access(panelLevel));
    hud.clear();
    CHECK(ui.focus() == replacement && ui.widget("hud", "level") == next.find(replacement));
    CHECK(next.find(replacement)->getComponent<Slider>()->value == .9f);
    CHECK(next.find(replacement)->getComponent<ProgressBar>()->value == .1f);
    CHECK(panel.at(0)->getComponent<RectTransform>()->parent == replacement);
    CHECK(ui.size() == 4);
}

static void rollback() {
    GameCanvas ui;
    WidgetTree hud(ui), other(ui), next(ui);
    const auto level = mount(hud, "hud", .2f, .4f);
    const auto guest = mount(other, "other", .6f, .8f);
    CHECK(other.attach(guest, level));
    auto* live = ui.findObject(guest);
    ui.setViewport({3, 4, 640, 480});
    ui.requestFocus(level);
    LiveWidgets batch(ui);
    batch.replace(hud, next);
    CHECK_ERROR(batch.run([&]() -> Status {
        const auto candidate = mount(next, "hud", .3f, .5f);
        CHECK(next.widget("other", "level") == live);
        CHECK(next.attach(guest, candidate));
        CHECK(next.access(guest)->bind(guest, "Slider", false, "hud#level.ProgressBar.value"));
        live->getComponent<Slider>()->value = 1;
        CHECK(live->addComponent<Label>());
        CHECK(live->removeComponent<ProgressBar>());
        live->setActive(false);
        CHECK(!ui.destroyObject(*live));
        ui.requestFocus(candidate);
        ui.setViewport({});
        return fail("Late Lua failure");
    }));
    CHECK(next.empty() && ui.size() == 4 && ui.widget("hud", "level") == hud.find(level));
    CHECK(ui.focus() == level && ui.viewport().width == 640);
    CHECK(ui.findObject(guest) == live && live->active() && !live->getComponent<Label>());
    CHECK(live->getComponent<Slider>()->value == .6f && live->getComponent<ProgressBar>()->value == .8f);
    CHECK(live->getComponent<RectTransform>()->parent == level && !next.access(guest));
    MUST(ui.frame(640, 480, {}, [](int, int, int, int, unsigned) { return true; }));
    CHECK(live->getComponent<Slider>()->value == .6f);
}

static void multiple() {
    GameCanvas ui;
    WidgetTree host(ui), guest(ui), a(ui), b(ui), extra(ui);
    const auto level = mount(host, "host", .1f, .2f);
    const auto child = mount(guest, "guest", .3f, .4f);
    CHECK(guest.attach(child, level));
    LiveWidgets batch(ui);
    batch.replace(guest, b);
    batch.replace(&host, a);
    batch.replace(nullptr, extra);
    auto all = [&]() -> Status {
        mount(b, "guest", .3f, .4f);
        mount(a, "host", .1f, .2f);
        mount(extra, "extra", .5f, .6f);
        return {};
    };
    CHECK_ERROR(batch.run([&]() -> Status {
        MUST(all());
        CHECK(a.attach(a.widget("level")->id(), b.widget("level")->id()));
        return {};
    }));
    CHECK(ui.size() == 4 && !ui.widget("extra"));
    CHECK(ui.widget("guest", "level")->getComponent<RectTransform>()->parent == level);
    MUST(batch.run(all));
    host.clear();
    guest.clear();
    CHECK(ui.size() == 6 && ui.widget("extra"));
    CHECK(ui.widget("guest", "level")->getComponent<RectTransform>()->parent == ui.widget("host", "level")->id());
}

static void incompatibleBinding() {
    GameCanvas ui;
    WidgetTree hud(ui), existing(ui), candidate(ui);
    const auto id = mount(hud, "hud", .1f, .2f);
    auto guest = mount(existing, "other", .3f, .4f);
    CHECK(existing.bind(guest, "Slider", false, "hud#level.Slider.value"));
    LiveWidgets tx(ui);
    tx.replace(hud, candidate);
    CHECK_ERROR(tx.run([&]() -> Status {
        auto level = candidate.create(RectTransform{}, Label{});
        CHECK(candidate.name(level, "level"));
        return {};
    }));
    CHECK(ui.widget("hud", "level")->id() == id && candidate.empty());
    MUST(ui.frame(640, 480, {}, [](int, int, int, int, unsigned) { return true; }));
    CHECK(existing.find(guest)->getComponent<Slider>()->value == .1f);
}

int main() {
    migration();
    rollback();
    multiple();
    incompatibleBinding();
}
