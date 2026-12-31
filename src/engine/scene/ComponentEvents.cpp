#include "core/World.hpp"

namespace Alpha::Engine::detail {

void ObjectState::finishChanges(bool commit) {
#if ALPHA_DOCUMENT_FORMATS
    if (patching) {
        for (auto& data : components) {
            if (!data.extensions) continue;
            auto& [fields, changes] = *data.extensions;
            if (commit)
                for (auto& [key, value] : changes) fields.insert_or_assign(key, std::move(value));
            changes.clear();
        }
        patching = false;
    }
#endif
    if (!changing) return;
    changing = false;
    if (!commit) {
        std::erase_if(components, [&](Data& data) {
            data.removing = false;
            if (data.added && data.script()) --scripted;
            return data.added;
        });
        world.scene.invalidateMembership();
        ++compositionRevision;
        return;
    }
    for (auto& data : components) {
        data.added = false;
        if (data.removing) {
            data.removing = false;
            data.retired = retiring = true;
        }
    }
    world.scene.invalidateSchedule();
}

void ObjectState::shutdownComponent(Data& data) {
    if (!data.script() || !data.awake) return;
    auto object = view();
    const auto& type = *data.descriptor->second.native;
    if (data.active) world.scheduler.dispatch(object, type, Event::OnDisable, 0);
    world.scheduler.dispatch(object, type, Event::OnDestroy, 0);
    data.awake = data.active = false;
}

void ObjectState::componentEvents(float dt, GameInput input) {
    for (std::size_t i = 0; i < components.size(); ++i) {
        if (!components[i].script() || components[i].retired) continue;
        const auto* descriptor = components[i].descriptor;
        auto emit = [&](Event event) {
            auto object = view();
            object.stepInput = input;
            const auto revision = compositionRevision;
            world.scheduler.dispatch(object, *descriptor->second.native, event, dt);
            if (revision != compositionRevision)
                i = static_cast<std::size_t>(lowerBound(descriptor->first) - components.begin());
            return !components[i].retired;
        };
        if (active && !components[i].awake) {
            components[i].awake = true;
            if (!emit(Event::Awake)) continue;
        }
        if (components[i].active != active) {
            components[i].active = active;
            if (!emit(active ? Event::OnEnable : Event::OnDisable)) continue;
        }
        if (!active) continue;
        if (!components[i].started) {
            components[i].started = true;
            if (!emit(Event::Start)) continue;
        }
        emit(Event::Update);
    }
    if (!retiring) return;
    simulating = false;
    for (auto& data : components) {
        if (!data.retired) continue;
        if (data.script()) --scripted;
        data.retired = false;
        ++compositionRevision;
        shutdownComponent(data);
        data.retired = true;
    }
    std::erase_if(components, [](const Data& data) { return data.retired; });
    retiring = false;
    ++compositionRevision;
}

}
