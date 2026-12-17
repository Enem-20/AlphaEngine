#include "Check.hpp"
#include <Alpha/Engine/Script.hpp>

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace game {
struct Score { static constexpr const char* type = "game.Score"; int value{}; };
struct Camera { int fov; };
using View = Camera;
struct FollowCamera : Camera {};
struct Map;
struct Node { Node* parent; std::shared_ptr<const View> camera; };
struct Local {
    int score;
    static constexpr bool saveState = true;
    std::string name;
    std::vector<int> ids;
    Alpha::Engine::Shared* exchange;
};
class Observer {
    [[maybe_unused]] const Map* map;
    std::array<std::optional<std::weak_ptr<const View>>, 2> views;
};
struct Player : Observer {
    std::vector<std::reference_wrapper<Camera>> cameras;
    Node& node;
    static inline unsigned updates{};
    std::span<const float> positions;
    static inline thread_local double timer;
};
}

using Access = std::map<std::string, bool>;
template<class T> Access describe() {
    Access result;
    Alpha::Engine::detail::scriptAccess<T>(&result, [](void* context, const char* key, bool write) noexcept {
        CHECK(static_cast<Access*>(context)->emplace(key, write).second);
    });
    return result;
}

static void contextComponents() {
    using namespace Alpha::Engine;
    using game::Score;
    Host host{};
    Transform transform{};
    Score score{};
    Object object{.transform = &transform, .context = &score,
        .getData = [](void* data, const char* type, std::size_t size, std::size_t alignment) noexcept -> void* {
            CHECK(std::string_view(type) == Score::type && size == sizeof(Score) && alignment == alignof(Score));
            return data;
        }};
    const ScriptContext ctx(host, object, {});
    CHECK(ctx.getComponent<Transform>() == &ctx.transform());
    ctx.getComponent<Transform>()->position.x = 8;
    CHECK(transform.position.x == 8);
    CHECK(ctx.getComponent<Score>() == &score);
    ctx.getComponent<Score>()->value = 4;
    CHECK(ctx.getComponent<const Score>()->value == 4);
    object.context = nullptr;
    CHECK(!ctx.getComponent<Score>());
}

int main() {
    contextComponents();
#if ALPHA_HAS_STATIC_REFLECTION
    using namespace game;
    CHECK(describe<Local>().empty());
    CHECK(describe<Observer>() == Access{{"game::Map", false}, {"game::Camera", false}});
    CHECK(describe<Player>() == Access{{"game::Map", false}, {"game::Camera", true}, {"game::Node", true},
        {"unsigned int", true}, {"float", false}});
    CHECK(describe<std::shared_ptr<const View>>() == Access{{"game::Camera", false}});
    CHECK(describe<Camera[2]>().empty());
    CHECK(describe<void*>() == Access{{"", true}});
    CHECK(describe<std::function<void()>>() == Access{{"", true}});
    CHECK(describe<std::vector<Camera*>>() == Access{{"game::Camera", true}});
    CHECK(describe<const Camera&>() == Access{{"game::Camera", false}});
    CHECK(describe<const FollowCamera*>() == Access{{"game::Camera", false}, {"game::FollowCamera", false}});
    CHECK(describe<std::pair<const FollowCamera*, FollowCamera*>>() ==
          Access{{"game::Camera", true}, {"game::FollowCamera", true}});
    CHECK(std::string_view(Alpha::Engine::detail::scriptAccessName<const View&>()) == "game::Camera");
#else
    CHECK(describe<game::Local>() == Access{{"*native*", true}});
#endif
}
