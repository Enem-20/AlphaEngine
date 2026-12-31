#pragma once
#include <Alpha/Engine/Physics.hpp>
#include <Alpha/Contracts/Result.hpp>

namespace Alpha::Engine::MegaDrive {
// Keep components in their original ECS columns. Only sort references, never
// move the components. Apply structural edits after the contact callbacks.
template<unsigned D, unsigned Capacity>
class ScenePhysics {
    using Body = Physics::PortableBody<D, Fixed>;
    static_assert(Capacity > 0);
    struct View {
        Body** bodies;
        Body& operator[](unsigned index) const { return *bodies[index]; }
    };
    Body* bodies_[Capacity];
    unsigned order_[Capacity];
    bool stepping_{};
public:
    Physics::PortableSolver<D, Fixed> solver;
    [[nodiscard]] Status step(auto& runtime, Fixed dt, auto&& contact) {
        if (stepping_ || !(dt > Fixed{})) return fail("Invalid physics step");
        unsigned count{};
        runtime.template each<Body>([&](Body& body) {
            if (count < Capacity) {
                bodies_[count] = &body;
                order_[count] = count;
            }
            ++count;
        });
        if (count > Capacity) return fail("Physics capacity exceeded");
        stepping_ = true;
        solver.advance(View{bodies_}, order_, count, dt, contact);
        stepping_ = false;
        return {};
    }
    [[nodiscard]] Status step(auto& runtime, Fixed dt = Fixed(1)) {
        return step(runtime, dt, [](const auto&, const auto&, const auto&) {});
    }
};
}
