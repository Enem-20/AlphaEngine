#pragma once

#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Engine/Column.hpp>
#include <algorithm>
#include <cmath>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace Alpha::Engine::UI {

class View {
    friend class Panel;
    struct Entry { std::string key; std::uint64_t id; };
    Runtime* runtime;
    std::uint64_t root;
    std::optional<std::uint64_t> scene_;
    std::vector<Entry> items;

    View(Runtime& game, std::uint64_t id, std::optional<std::uint64_t> scene)
        : runtime(&game), root(id), scene_(scene) {}
    GameObject* findObject(std::uint64_t id) const {
        return active() ? runtime->findObject(id) : nullptr;
    }
public:
    bool active() const {
        if (!root) return false;
        if (!scene_) return true;
        auto revision = runtime->sceneRevision();
        return revision && *revision == *scene_;
    }
    GameObject* object(std::string_view key = {}) const {
        if (key.empty()) return findObject(root);
        auto it = std::ranges::find(items, key, &Entry::key);
        return it == items.end() ? nullptr : findObject(it->id);
    }
    template<class T> T* get(std::string_view key = {}) const {
        auto* item = object(key);
        return item ? item->getComponent<T>() : nullptr;
    }
    bool clicked(std::string_view key) const {
        const auto* button = get<Button>(key);
        return button && button->clicked;
    }
    [[nodiscard]] Status setText(std::string_view key, std::string caption) const {
        auto* label = get<Text>(key);
        if (!label) return fail("Missing UI text: " + std::string(key));
        label->text = std::move(caption);
        return {};
    }
    [[nodiscard]] Status show(bool visible) const {
        auto* canvas = get<Canvas>();
        if (!canvas) return fail("Missing UI panel");
        canvas->visible = visible;
        return {};
    }
    [[nodiscard]] Status destroy() {
        if (!root) return {};
        if (!active()) return fail("UI scene was replaced");
        for (const auto& item : items) {
            if (findObject(item.id))
                if (auto status = runtime->destroyObject(item.id); !status) return status;
        }
        items.clear();
        if (findObject(root))
            if (auto status = runtime->destroyObject(root); !status) return status;
        root = 0;
        return {};
    }
};

class Panel {
    struct Row {
        float height;
        std::string key;
        std::optional<Text> text;
        std::optional<Button> button;
        std::optional<ProgressBar> progress;
        std::optional<Image> image;
        std::optional<Slider> slider;
    };
    PanelStyle style;
    std::vector<Row> rows;

    template<class T> static Status attach(GameObject& object, const T& component) {
        auto added = object.addComponent(component);
        if (!added) return std::unexpected(std::move(added).error());
        return {};
    }

    Status populate(View& view, GameObject& root) const {
        ColumnLayout column(style);
        if (auto status = attach(root, style.canvas); !status) return status;
        if (auto status = attach(root, Image{.color=style.background}); !status) return status;
        for (const auto& row : rows) {
            if (!row.key.empty() && std::ranges::find(view.items, row.key, &View::Entry::key) != view.items.end())
                return fail("Duplicate UI control: " + row.key);
            auto object = view.runtime->createObject(row.key.empty() ? "UI" : row.key);
            if (!object) return std::unexpected(std::move(object).error());
            auto& child = **object;
            view.items.push_back({row.key, child.id()});
            auto rect = column.row(root.id(), row.height);
            if (auto status = attach(child, rect); !status) return status;
            if (row.text) if (auto status = attach(child, *row.text); !status) return status;
            if (row.button) if (auto status = attach(child, *row.button); !status) return status;
            if (row.progress) if (auto status = attach(child, *row.progress); !status) return status;
            if (row.image) if (auto status = attach(child, *row.image); !status) return status;
            if (row.slider) if (auto status = attach(child, *row.slider); !status) return status;
        }
        auto rect = column.root();
        if (!std::isfinite(rect.height)) return fail("Invalid UI panel height");
        return attach(root, rect);
    }
public:
    explicit Panel(PanelStyle settings = {}) : style(settings) {}

    Panel& text(Text text, std::string key = {}, float height = 0) {
        if (!height) height = text.size * 1.4f * (1 + std::ranges::count(text.text, '\n'));
        rows.push_back({height, std::move(key), std::move(text)});
        return *this;
    }
    Panel& label(std::string caption, std::string key = {}) {
        return text(Text{std::move(caption)}, std::move(key));
    }
    Panel& title(std::string caption) {
        return text(Text{std::move(caption), 32});
    }
    Panel& button(std::string caption, std::string key = {}, Button colors = {}, float height = 44) {
        return buttonText(Text{std::move(caption)}, std::move(key), colors, height);
    }
    Panel& buttonText(Text caption, std::string key, Button colors = {}, float height = 44) {
        if (key.empty()) key = caption.text;
        rows.push_back({height, std::move(key), std::move(caption), colors});
        return *this;
    }
    Panel& progress(std::string key, float value, float height = 8) {
        return progress(std::move(key), ProgressBar{value}, height);
    }
    Panel& progress(std::string key, ProgressBar bar, float height = 8) {
        rows.push_back({.height=height, .key=std::move(key), .progress=bar});
        return *this;
    }
    Panel& slider(std::string key, float value, float height = 26) {
        return slider(std::move(key), Slider{value}, height);
    }
    Panel& slider(std::string key, Slider slider, float height = 26) {
        rows.push_back({.height=height, .key=std::move(key), .slider=slider});
        return *this;
    }
    Panel& image(Image image, float height, std::string key = {}) {
        rows.push_back({.height=height, .key=std::move(key), .image=std::move(image)});
        return *this;
    }
    [[nodiscard]] Result<View> build(Runtime& game, std::optional<std::uint64_t> scene = {}) const {
        if (scene) {
            auto revision = game.sceneRevision();
            if (!revision || *revision != *scene) return fail("UI scene was replaced");
        }
        if (!style.valid()) return fail("Invalid UI panel dimensions");
        for (const auto& row : rows) {
            if (!(row.height > 0)) return fail("Invalid UI row height");
            if (row.button && row.key.empty()) return fail("UI button needs a caption or a key");
        }
        auto root = game.createObject("Panel");
        if (!root) return std::unexpected(std::move(root).error());
        View view(game, (*root)->id(), scene);
        if (auto status = populate(view, **root); !status) {
            (void)view.destroy();
            return std::unexpected(std::move(status).error());
        }
        return view;
    }
};

}
