#pragma once
#include <string_view>

namespace Editor {
inline std::string_view codeHelp(std::string_view signature) {
    struct Entry { std::string_view name, help; };
    static constexpr Entry entries[]{
        {"runtime.draw", "Returns the current frame's draw command buffer."},
        {"runtime.overlay", "Returns the overlay drawing interface."},
        {"runtime.meshes", "Provides access to mesh rendering."},
        {"runtime.useAtlas", "Loads a typed sprite atlas from a resource path."},
        {"runtime.ui", "Returns the runtime UI system."},
        {"runtime.audio", "Returns the audio interface."},
        {"runtime.input", "Reads input for a player port. Defaults to port 0."},
        {"runtime.windows", "Provides access to application windows."},
        {"runtime.jobs", "Returns the job scheduler."},
        {"runtime.shared", "Returns the device's shared services."},
        {"runtime.capabilities", "Reports features supported by the device."},
        {"runtime.graphicsInfo", "Queries the active graphics device."},
        {"runtime.settings", "Provides access to device settings."},
        {"runtime.currentSettings", "Reads the current settings."},
        {"runtime.applySettings", "Applies new device settings."},
        {"runtime.saveSettings", "Writes the current settings to disk."},
        {"runtime.reloadSettings", "Reloads settings from disk."},
        {"runtime.resources", "Provides access to game resources."},
        {"runtime.loadResource", "Loads a resource by path."},
        {"runtime.invalidateResource", "Invalidates a cached resource by path."},
        {"runtime.assetRevision", "Returns the current asset revision."},
        {"runtime.sceneRevision", "Returns the current scene revision."},
        {"runtime.createObject", "Creates a named object in the scene."},
        {"runtime.findObject", "Finds an object by ID or returns null."},
        {"runtime.destroyObject", "Removes a scene object by ID."},
        {"runtime.registerComponents", "Registers component types with the scene."},
        {"runtime.mayHaveComponent", "Checks if the scene can contain a component type."},
        {"runtime.each", "Visits objects with the specified components."},
        {"runtime.beginGameScope", "Starts a scope for game objects."},
        {"runtime.endGameScope", "Ends the current game scope."},
        {"runtime.serializeGame", "Encodes game state into memory."},
        {"runtime.deserializeGame", "Restores game state from encoded data."},
        {"runtime.saveGame", "Saves game state to a file."},
        {"runtime.saveGameAsync", "Starts an asynchronous game save."},
        {"runtime.loadGame", "Restores game state from a file."},
        {"runtime.loadModule", "Loads a module from a file."},
        {"runtime.loadBuiltin", "Loads a built-in module from its entry point."},
        {"runtime.hasModule", "Checks if a named module is loaded."},
        {"runtime.unloadModule", "Unloads a named module."},
        {"runtime.enableLuaHints", "Enables generation of Lua API hints."},
        {"runtime.watchDirectory", "Watches a directory for module changes."},
        {"runtime.watchModules", "Enables monitoring of module changes."},
        {"runtime.tick", "Advances the runtime by a time step in seconds."},
        {"runtime.shouldQuit", "Checks whether exit was requested."},
        {"runtime.requestQuit", "Requests application exit."},
        {"runtime.shutdown", "Shuts down runtime services."},
        {"ui:mount", "Mounts the root of a UI tree."},
        {"ui:state", "Creates reactive UI state."},
        {"ui:bind", "Computes a value from state dependencies."},
        {"ui:findObject", "Finds a UI object by ID."},
        {"self:getComponent", "Looks up a component on this object."},
        {"getComponent", "Looks up a component by type."},
        {"addComponent", "Adds a component to this object."},
        {"createObject", "Creates a named scene object."},
        {"lerp", "Interpolates from x to y using weight s."},
        {"mul", "Multiplies vectors or matrices."},
        {"dot", "Returns the dot product of two vectors."},
        {"normalize", "Returns a vector of unit length."},
        {"saturate", "Clamps the value to the range 0 to 1."},
        {"clamp", "Limits the value to the specified range."},
        {"Sample", "Samples a texture at the given coordinates."}
    };
    auto name = signature.substr(0, signature.find_first_of("(<"));
    if (!name.empty())
        for (const auto& entry : entries)
            if (entry.name == name) return entry.help;
    return {};
}
}
