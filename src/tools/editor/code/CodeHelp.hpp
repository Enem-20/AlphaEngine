#pragma once
#include <string_view>

namespace Editor {
struct ReflectionHelp {
    struct Entry {
        std::string_view signature, description;
        constexpr auto key() const { return signature.substr(0, signature.find_first_of("(<")); }
        constexpr auto name() const { return key().substr(key().find_last_of(':') + 1); }
    };
    static constexpr Entry reflect{"^^T", "Reflect a type or entity into a std::meta::info value."};
    static constexpr Entry splice{"[: reflection :]", "Splice the reflected entity into this expression or declaration."};
    static constexpr Entry expand{"template for (constexpr auto item : range)", "Expand the body once for each element at compile time."};
    static constexpr Entry entries[]{
        {"std::define_static_array(range)", "Copy the range into static storage and return a span of its elements."},
        {"std::define_static_object(value)", "Store the value statically and return a pointer to it."},
        {"std::define_static_string(range)", "Return a pointer to a null-terminated string in static storage."},
        {"std::meta", "C++26 reflection utilities from the <meta> header."},
        {"std::meta::access_context", "Choose which declarations are accessible during reflection."},
        {"std::meta::access_context::current()", "Use the access privileges of this point in the program."},
        {"std::meta::access_context::unchecked()", "Ignore access control when inspecting members."},
        {"std::meta::access_context::unprivileged()", "Inspect declarations without special access privileges."},
        {"std::meta::annotations_of(entity)", "List the annotations attached to the reflected entity."},
        {"std::meta::annotations_of_with_type(entity, type)", "List annotations matching the reflected type."},
        {"std::meta::bases_of(type, context)", "List accessible direct base relationships."},
        {"std::meta::can_substitute(target, arguments)", "Check whether substituting the reflected arguments is valid."},
        {"std::meta::dealias(entity)", "Follow aliases to the underlying reflected entity."},
        {"std::meta::display_string_of(entity)", "Get a human-readable representation of a reflection."},
        {"std::meta::enumerators_of(type)", "List enumerators of the reflected enumeration."},
        {"std::meta::extract<T>(entity)", "Extract a value of type T from a reflection."},
        {"std::meta::has_identifier(entity)", "Check that identifier_of can retrieve a name."},
        {"std::meta::has_template_arguments(entity)", "Check whether the reflection has template arguments."},
        {"std::meta::identifier_of(entity)", "Get the unqualified identifier. Use has_identifier for anonymous entities."},
        {"std::meta::info", "The compile-time value type returned by the ^^ reflection operator."},
        {"std::meta::is_accessible(entity, context)", "Check access to the entity in the given context."},
        {"std::meta::is_class_type(entity)", "Check whether the reflection represents a class type."},
        {"std::meta::is_deleted(entity)", "Check whether the reflected function is deleted."},
        {"std::meta::is_enum_type(entity)", "Check whether the reflection represents an enumeration type."},
        {"std::meta::is_function(entity)", "Check whether the reflection represents a function."},
        {"std::meta::is_function_template(entity)", "Check whether the reflection represents a function template."},
        {"std::meta::is_nonstatic_data_member(entity)", "Check whether the entity is a non-static data member."},
        {"std::meta::is_public(entity)", "Check whether the entity has public access."},
        {"std::meta::is_static_member(entity)", "Check whether the entity is a static member."},
        {"std::meta::is_template(entity)", "Check whether the entity is a template."},
        {"std::meta::is_type(entity)", "Check whether the reflection represents a type."},
        {"std::meta::members_of(entity, context)", "List accessible members of a reflected class or namespace."},
        {"std::meta::nonstatic_data_members_of(type, context)", "List accessible non-static fields in declaration order."},
        {"std::meta::parameters_of(function)", "List the reflected function parameters."},
        {"std::meta::parent_of(entity)", "Get the enclosing reflected entity."},
        {"std::meta::reflect_constant(value)", "Reflect the value of a constant expression."},
        {"std::meta::reflect_object(object)", "Reflect an object by identity."},
        {"std::meta::return_type_of(function)", "Get the reflected return type of a function."},
        {"std::meta::source_location_of(entity)", "Get the source location of a reflected declaration."},
        {"std::meta::static_data_members_of(type, context)", "List accessible static data members."},
        {"std::meta::substitute(target, arguments)", "Apply reflected arguments to a template."},
        {"std::meta::template_arguments_of(entity)", "List the arguments of a reflected specialization."},
        {"std::meta::template_of(entity)", "Get the template of a reflected specialization."},
        {"std::meta::type_of(entity)", "Get the reflected type of an entity."}
    };
};

inline std::string_view codeHelp(std::string_view signature) {
    if (signature.empty()) return {};
    if (signature.ends_with(".start(Runtime& runtime) -> Status") ||
        signature.ends_with("->start(Runtime& runtime) -> Status"))
        return "Initializes the application before the first frame. A failed status stops startup.";
    if (signature.ends_with(".frame(Runtime& runtime, float dt) -> Status") ||
        signature.ends_with("->frame(Runtime& runtime, float dt) -> Status"))
        return "Runs one application frame. dt is the elapsed time in seconds.";
    if (signature == ReflectionHelp::reflect.signature) return ReflectionHelp::reflect.description;
    if (signature == ReflectionHelp::splice.signature) return ReflectionHelp::splice.description;
    if (signature == ReflectionHelp::expand.signature) return ReflectionHelp::expand.description;
    if (signature.starts_with("std::"))
        for (const auto& entry : ReflectionHelp::entries)
            if (entry.signature == signature) return entry.description;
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
        {"ui:widget", "Use (id) locally or (screen, key) for a published widget. Returns nil if missing."},
        {"ui:publish", "Exposes this screen by name on the current canvas."},
        {"ui:name", "Registers an object under a unique name in this screen."},
        {"ui:attach", "Parents a widget without transferring ownership. Pass nil to detach."},
        {"canvas.widget", "Finds a published widget. Omit the key to get the root."},
        {"canvas.reparent", "Moves a widget under a new parent. Zero detaches it."},
        {"tree.publish", "Exposes named widgets to other screens on this canvas."},
        {"tree.name", "Assigns a local identifier to a widget."},
        {"tree.attach", "Attaches a widget by parent ID or screen#key."},
        {"tree.bind", "Copies a property each frame using a screen#key.Component.field address."},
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
        for (const auto& entry : entries) {
            if (entry.name == name) return entry.help;
            auto split = entry.name.find(':');
            if (split != entry.name.npos && name.size() == entry.name.size() && name[split] == '.' &&
                name.substr(0, split) == entry.name.substr(0, split) && name.substr(split + 1) == entry.name.substr(split + 1))
                return entry.help;
        }
    return {};
}
}
