#include <Alpha/Engine/PortablePhysics.hpp>

namespace Alpha::Engine::Physics {
template class PortableWorld<2, 8, Fixed16>;
template class PortableWorld<3, 8, Fixed16>;
static_assert(sizeof(PortableWorld<2, 128, Fixed16>) + sizeof(PortableWorld<3, 128, Fixed16>) < 24 * 1024);
}
