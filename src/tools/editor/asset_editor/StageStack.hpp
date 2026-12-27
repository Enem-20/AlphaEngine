#pragma once

#include "StageField.hpp"
#include "Project.hpp"
#include <concepts>
#include <memory>
#include <tuple>

namespace Editor {

class ScriptInspector;

template<class T>
concept StageHierarchy = requires(T& editor, Surface& ui) {
    { editor.hierarchy(ui, 0, 0) } -> std::same_as<void>;
} || requires(T& editor, Surface& ui, const std::vector<std::string>& sources) {
    { editor.hierarchy(ui, 0, 0, sources) } -> std::same_as<void>;
};

template<class T>
concept AssetPanel = StageHierarchy<T> && requires(T& editor) {
    typename T::Inspector;
    typename T::Viewport;
    { editor.stage.field } -> std::same_as<StageField&>;
};

template<class T>
concept EditorStage = (AssetPanel<T> || requires(T& editor) { editor.stage.objects; }) &&
requires(T& editor, ScriptInspector& script) {
    { editor.history(script, false) } -> std::same_as<Status>;
    { editor.cancel() } -> std::same_as<bool>;
    { T::sceneNavigation } -> std::convertible_to<bool>;
    { T::usesTiles } -> std::convertible_to<bool>;
};

template<EditorStage... Stages>
class StageStack {
    std::tuple<std::unique_ptr<Stages>...> slots_;

    template<class F> void each(F fn) {
        auto apply = [&](auto* editor) {
            if (editor) fn(*editor);
        };
        (apply(get<Stages>()), ...);
    }

    template<class T> auto& slot() { return std::get<std::unique_ptr<T>>(slots_); }

public:
    template<class T> T* get() const { return std::get<std::unique_ptr<T>>(slots_).get(); }

    template<class T> void open(std::unique_ptr<T> editor) { slot<T>() = std::move(editor); }

    static bool forFile(const std::filesystem::path& path, const std::filesystem::path& assets, auto openEditor) {
        auto match = [&]<class T>() {
            if constexpr (requires { T::accepts(path, assets); }) {
                if (T::accepts(path, assets)) {
                    openEditor.template operator()<T>();
                    return true;
                }
            }
            return false;
        };
        return (match.template operator()<Stages>() || ...);
    }

    static bool supports(const std::filesystem::path& path, const std::filesystem::path& assets) {
        return forFile(path, assets, []<class T> {});
    }

    Scene* scene() const {
        Scene* result{};
        auto find = [&](auto* editor) {
            if constexpr (requires { editor->stage.scene(); })
                if (editor && !result) result = &editor->stage.scene();
        };
        (find(get<Stages>()), ...);
        return result;
    }

    Status sync(Document& document) {
        Status status;
        each([&](auto& editor) {
            if constexpr (requires { editor.stage.sync(document); })
                if (status) status = editor.stage.sync(document);
        });
        return status;
    }

    bool readyToSave() const {
        auto ready = [](auto* editor) {
            if constexpr (requires { editor->stage.dragging(); })
                return !editor || !editor->stage.dragging();
            else return true;
        };
        return !blocked() && (ready(get<Stages>()) && ...);
    }

    Status reloadFiles(const auto& document, auto changed) {
        Status result{};
        auto reload = [&](auto& editor) {
            if constexpr (requires { editor->path(); editor->reload(document.text); }) {
                if (!editor || !changed(editor->path())) return;
                editor->stage.field.cancel();
                if (editor->path() != document.path) {
                    editor.reset();
                    return;
                }
                if (auto status = editor->reload(document.text); !status) {
                    result = fail("Cannot preview " + document.path.filename().string() + ": " + status.error());
                    editor.reset();
                }
            }
        };
        (reload(slot<Stages>()), ...);
        return result;
    }

    void refreshAssets() {
        each([](auto& editor) {
            if constexpr (requires { editor.stage.refresh(); }) editor.stage.refresh();
        });
    }

    void rejected(const std::string& error) {
        visit([&](auto& editor) {
            if constexpr (requires { editor.stage.rejected(error); }) editor.stage.rejected(error);
        });
    }

    bool active() const { return (get<Stages>() || ...); }

    template<class F> bool visit(F&& fn) const {
        return ((get<Stages>() && (fn(*get<Stages>()), true)) || ...);
    }

    template<class F> bool visitPanel(F&& fn) const {
        bool handled{};
        visit([&]<class T>(T& editor) {
            if constexpr (AssetPanel<T>) {
                handled = true;
                fn(editor);
            }
        });
        return handled;
    }

    StageField* field() const {
        StageField* result{};
        visitPanel([&](auto& editor) { result = &editor.stage.field; });
        return result;
    }

    bool sceneNavigation() const {
        bool allowed = true;
        visit([&](auto& editor) { allowed = editor.sceneNavigation; });
        return allowed;
    }

    bool usesTiles() const {
        bool tiles{};
        visit([&](auto& editor) { tiles = editor.usesTiles; });
        return tiles;
    }

    bool blocked() const {
        auto blocks = [](auto* editor) {
            if constexpr (requires { editor->blocked(); }) return editor && editor->blocked();
            else return false;
        };
        return (blocks(get<Stages>()) || ...);
    }

    bool clear() {
        if (blocked()) return false;
        (slot<Stages>().reset(), ...);
        return true;
    }

    void closeFiles(auto matches) {
        auto close = [&](auto& editor) {
            if constexpr (requires { editor->path(); })
                if (editor && matches(editor->path())) editor.reset();
        };
        (close(slot<Stages>()), ...);
    }

    void dismiss(auto onScene) {
        visit([&]<class T>(T& editor) {
            if constexpr (requires { editor.blocked(); })
                if (editor.blocked()) return;
            slot<T>().reset();
            if (!active()) onScene();
        });
    }

    void escape(auto onScene) {
        bool cancelled{};
        visit([&](auto& editor) { cancelled = editor.cancel(); });
        if (!cancelled) dismiss(onScene);
    }
};
}
