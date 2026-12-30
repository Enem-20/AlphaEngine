#pragma once
#include <string>

namespace Editor {
enum class SaveState { Open, Untracked, Blocked, Offline, Checking, Unbound, Draft };
enum class AccessReason { None, Checkout, Locked, Outdated, Mapping, Pending };
struct SaveCheckout {
    std::string path;
    SaveState state{SaveState::Blocked};
    std::string message;
    bool exclusive{};
    AccessReason reason{AccessReason::None};
    bool added{}; // An open for add is not an edit of the synced file.
    bool localSave{}; // Private storage is available independently of workspace permissions.
    bool syncing{};   // A checkout is running. Local saves remain available.

    static constexpr bool writable(SaveState value) {
        return value == SaveState::Open || value == SaveState::Untracked || value == SaveState::Unbound;
    }
    bool editable() const { return localSave || writable(state); }
    bool canDraft() const { return localSave && state != SaveState::Draft; }
};
} // namespace Editor
