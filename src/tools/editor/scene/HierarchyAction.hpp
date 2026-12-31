#pragma once

namespace Editor {
enum class HierarchyAction {
    None, New, Empty2D, Empty3D, Child, Focus, SelectParent, Rename, Duplicate, Detach, Delete,
    CreateOrigin, ViewOrigin, ApplyOrigin, RevertOrigin, UnpackOrigin, AddComponent,
    ResetView, ToggleGrid, ToggleSnap, NewScene2D, NewScene3D, RenameScene, DeleteScene,
    ViewUI, IsolateUI, OpenSource, KeepPose, ResetPlayPose, TogglePlayActive, Pyramid, PointLight, ReflectionProbe
};

constexpr bool writesHierarchy(HierarchyAction action) {
    using Action = HierarchyAction;
    switch (action) {
    case Action::Focus: case Action::SelectParent: case Action::ResetView: case Action::ToggleGrid: case Action::ToggleSnap:
    case Action::ViewOrigin: case Action::ViewUI: case Action::IsolateUI: case Action::OpenSource:
    case Action::KeepPose: case Action::ResetPlayPose: case Action::TogglePlayActive:
    case Action::None: return false;
    default: return true;
    }
}
}
