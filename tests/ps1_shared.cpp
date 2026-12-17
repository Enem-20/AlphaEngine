#include <Alpha/Engine/Shared.hpp>
#include <cstring>

using namespace Alpha::Engine;

int main() {
    Shared old;
    {
        detail::SharedOwner owner;
        Shared messages(owner.service);
        old = messages;
        if (Shared{}.add("score", 1) || messages.get("missing") || messages.push("", "value")) return 1;
        if (!messages.push("queue", "old") || !messages.push("queue", "later") ||
            !messages.push("other", "retained") || !messages.set("queue", {"a\0b", 3}) ||
            !messages.push("queue", {})) return 2;
        auto head = messages.get("queue");
        auto taken = messages.take("queue");
        if (!head || !taken || head->size() != 3 || std::memcmp(head->data(), "a\0b", 3) ||
            taken->size() != 3 || std::memcmp(taken->data(), "a\0b", 3)) return 3;
        auto empty = messages.take("queue");
        if (!empty || !empty->empty() || messages.take("queue")) return 4;
        constexpr auto limit = 1ll << 53;
        auto max = messages.add("other", limit);
        if (!max || *max != limit || messages.add("other", 1) || messages.add("other", -limit - 1)) return 5;
        auto reset = messages.add("other", -limit);
        auto min = messages.add("other", -limit);
        if (!reset || *reset || !min || *min != -limit || messages.add("other", -1)) return 6;
        auto retained = messages.take("other");
        if (!retained || *retained != "retained") return 7;
        char value[513]{};
        if (!messages.set("key", "ok") || messages.set("key", {value, 513})) return 8;
        unsigned count{};
        while (messages.push("fill", {value, 512})) ++count;
        if (!count || messages.set("key", {value, 512})) return 9;
        auto preserved = messages.get("key");
        if (!preserved || *preserved != "ok" || !messages.set("fill", "replaced")) return 10;
        auto replaced = messages.take("fill");
        if (!replaced || *replaced != "replaced" || messages.take("fill")) return 11;
    }
    if (old.get("key") || old.set("key", "late") || old.add("other", 0)) return 12;
    detail::SharedOwner owner;
    Shared current(owner.service);
    if (current.get("key") || !current.set("key", "fresh") || old.take("key")) return 13;
    auto fresh = current.get("key");
    if (!fresh || *fresh != "fresh") return 14;
    auto zero = current.add("other", 0);
    if (!zero || *zero) return 15;
    return 0;
}
