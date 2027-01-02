#pragma once

#include "PlayApi.hpp"

namespace Editor {
void describeComponents(std::vector<ComponentSource>& types);
void describeReferences(std::vector<ComponentSource>& types);
PlayApi::Status validateComponent(const PlayApi::Component& component);
double readProperty(Alpha::Engine::GameObject* live, const PlayApi::Component& component,
                    const Alpha::Engine::Levels::Property& property);
std::string readTextProperty(Alpha::Engine::GameObject* live, const PlayApi::Component& component,
                             const Alpha::Engine::Levels::Property& property);
bool writeProperty(Alpha::Engine::GameObject* live, const PlayApi::Component& component,
                    const Alpha::Engine::Levels::Property& property);
}
