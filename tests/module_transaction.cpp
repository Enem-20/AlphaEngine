#include "Check.hpp"
#include <Alpha/Engine/Runtime.hpp>

using namespace Alpha::Engine;

namespace {
struct TestPayload {
    std::string text;
};

struct Table {
    static constexpr auto serviceId = "Test.Table";
    int (*call)();
};
struct Incompatible {
    static constexpr auto serviceId = "Test.Table";
    double (*call)(double);
};
constexpr Table functions{[] { return 12; }};
ServiceReader services;
const Host* engine{};
bool reportFailure{};
int restored{};

template<bool reject>
const Module* provider() noexcept {
    static constexpr Behaviour script{
        .type = "Reload",
        .create = [](const Host* host, const char*) noexcept -> void* {
            engine = host;
            services = host->services;
            return &services;
        },
        .destroy = [](void*) noexcept {},
        .onEvent = [](void*, Object*, Event, float) noexcept {},
        .save = [](void*, WriteBytes, void*) noexcept { return true; },
        .load = [](void*, Object* object, const char*, std::size_t) noexcept {
            object->transform->position.x = 93;
            object->get<TestPayload>()->text = "new";
            if (++restored != 2 || !reject) return true;
            if (reportFailure) engine->reportError(engine->context, "restore rejected");
            return reportFailure;
        }
    };
    static const Module module{.name = "Provider", .behaviours = &script, .behaviourCount = 1,
                               .services = exportServices<functions>};
    return &module;
}
}

int main() {
    auto game = MUST(Runtime::create({.workers = 2, .headless = true}));
    MUST(game.loadBuiltin(provider<false>));
    GameObject* objects[2]{};
    TestPayload* values[2]{};
    for (int i = 0; i < 2; ++i) {
        objects[i] = MUST(game.createObject("item"));
        objects[i]->transform().position.x = 17;
        values[i] = MUST(objects[i]->addComponent<TestPayload>());
        values[i]->text = "old";
        MUST(objects[i]->addBehaviour("Reload"));
    }
    MUST(game.tick(.01f));
    CHECK(!provider<false>()->service<Incompatible>());
    CHECK(!services.get<Incompatible>("Provider"));
    CHECK(services.get<Table>("Provider")->call() == 12);
    for (bool reported : {false, true}) {
        reportFailure = reported;
        restored = 0;
        auto rejected = game.loadBuiltin(provider<true>);
        CHECK(!rejected && restored == 2);
        if (reported) CHECK(rejected.error().contains("restore rejected"));
        for (int i = 0; i < 2; ++i) {
            CHECK(objects[i]->transform().position.x == 17);
            CHECK(objects[i]->getComponent<TestPayload>() == values[i] && values[i]->text == "old");
        }
    }
    MUST(game.loadBuiltin(provider<false>));
    for (int i = 0; i < 2; ++i) {
        CHECK(objects[i]->transform().position.x == 93);
        CHECK(values[i]->text == "new");
    }
}
