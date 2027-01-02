#pragma once

#include <Alpha/Engine/WidgetProperties.hpp>
#include <Alpha/Engine/WidgetStorage.hpp>
#include <Alpha/Engine/WidgetStyle.hpp>

#if ALPHA_HAS_STATIC_REFLECTION || ALPHA_DOCUMENT_FORMATS
#include <span>
namespace Alpha::Engine::UI {
#if ALPHA_PROJECT_PALETTES
const WidgetStyle* projectWidgetStyle(std::string_view name);
#endif

#if !ALPHA_PS1 || ALPHA_WIDGET_TWEENS
// Offsets are relative to the authored rectangle, in canvas units. The screen
// owns its clock, so redraws, extra views and pauses cannot advance it twice.
struct WidgetTween {
    unsigned id{};
    float x{}, y{}, baseX{}, baseY{}, elapsed{};
    unsigned short duration{}, delay{};
    unsigned char easing{}, repeat{};
    bool started{};

    constexpr bool set(std::string_view key, double v) {
        if (key == "tweenX" || key == "tweenY") {
            if (!(v >= -16384 && v <= 16384)) return false;
            (key == "tweenX" ? x : y) = float(v);
            return true;
        }
        if (!(v >= 0 && v <= 65535) || v != unsigned(v)) return false;
        if (key == "tweenMs") duration = static_cast<unsigned short>(v);
        else if (key == "tweenDelayMs") delay = static_cast<unsigned short>(v);
        else if (key == "tweenEase" && v <= 3) easing = static_cast<unsigned char>(v);
        else if (key == "tweenLoop" && v <= 2) repeat = static_cast<unsigned char>(v);
        else return false;
        return true;
    }
    constexpr bool advance(RectTransform& rect, float dt) {
        if (!duration) return true;
        if (!started) {
            started = true;
            baseX = rect.x;
            baseY = rect.y;
            elapsed = -float(delay);
        }
        elapsed += dt * 1000;
        if (!repeat && elapsed >= duration) {
            rect.x = baseX;
            rect.y = baseY;
            return true;
        }
        const unsigned cycle = unsigned(duration) * (repeat == 2 ? 2u : 1u);
        if (elapsed >= cycle) elapsed -= float(unsigned(elapsed / cycle) * cycle);
        float t = elapsed > 0 ? elapsed / duration : 0;
        if (t > 1) t = 2 - t;
        if (easing == 1) t = t * t * (3 - 2 * t);
        else if (easing == 2) t *= t;
        else if (easing == 3) t = t * (2 - t);
        rect.x = baseX + x * (1 - t);
        rect.y = baseY + y * (1 - t);
        return false;
    }
};
#endif

class WidgetTree {
    friend struct WidgetLink;
    WidgetStorage storage_;
    WidgetLayoutPolicy layout_;
#if !ALPHA_PS1 || ALPHA_WIDGET_TWEENS
    std::unique_ptr<std::vector<WidgetTween>> tweens_;
#endif
#if ALPHA_EDITOR && !ALPHA_PS1
    friend class LiveWidgets;
    // A retired Lua screen may still run OnDisable / OnDestroy before clear().
    bool retiring_{};
    struct InitialValue {
        unsigned id;
        float value;
        bool slider;
    };
    std::vector<InitialValue> initial_;
    void rememberValues() {
        initial_.clear();
        for (unsigned i = 0; i < size(); ++i) {
            auto* item = at(i);
            if (auto* slider = item->getComponent<Slider>())
                initial_.push_back({item->id(), slider->value, true});
            if (auto* progress = item->getComponent<ProgressBar>())
                initial_.push_back({item->id(), progress->value, false});
        }
    }
#endif
    GameCanvas::Object* linked(const WidgetLink& link) {
        return storage_.canvas().lookup(link.screen, link.key, link.outgoing);
    }
public:
    explicit WidgetTree(GameCanvas& canvas) : storage_(canvas) {
        storage_.onRemoval(this, [](void* context) {
            auto& tree = *static_cast<WidgetTree*>(context);
            tree.layout_.reflow(tree.storage_);
        });
    }
    class Mount {
        WidgetTree& tree_;
        WidgetSchema::ColumnStyle column_{};
    public:
        explicit Mount(WidgetTree& tree) : tree_(tree) { tree_.layout_.column = &column_; }
        Mount(const Mount&) = delete;
        ~Mount() { tree_.layout_.column = nullptr; tree_.layout_.root = 0; }
        bool finish() {
            if (!tree_.layout_.finish(tree_.storage_, column_)) return false;
#if ALPHA_EDITOR && !ALPHA_PS1
            tree_.rememberValues();
#endif
            return true;
        }
    };

    unsigned size() const { return storage_.size(); }
    bool empty() const { return storage_.empty(); }
    void customPainter() { storage_.customPainter(); }
    bool accessed() const { return storage_.accessed(); }
    unsigned create() { return storage_.create(); }
    bool destroy(unsigned id) { return storage_.destroy(id); }
    GameCanvas::Object* find(unsigned id) { return storage_.find(id); }
    GameCanvas::Object* at(unsigned index) { return storage_.at(index); }
    bool publish(std::string_view screen) {
#if ALPHA_EDITOR && !ALPHA_PS1
        if (retiring_) return false;
#endif
        return storage_.publish(screen);
    }
    bool name(unsigned id, std::string_view key) { return storage_.name(id, key); }
    GameCanvas::Object* widget(std::string_view key) { return storage_.lookup(key); }
    GameCanvas::Object* widget(std::string_view screen, std::string_view key) {
#if ALPHA_EDITOR && !ALPHA_PS1
        if (retiring_) return nullptr;
#endif
        return storage_.canvas().widget(screen, key);
    }
    WidgetTree* access(unsigned id) {
        if (find(id)) return this;
#if ALPHA_EDITOR && !ALPHA_PS1
        if (retiring_) return nullptr;
#endif
        return static_cast<WidgetTree*>(storage_.publishedOwner(id));
    }
    bool attach(unsigned id, unsigned parent) {
        return access(id) && storage_.canvas().reparent(id, parent);
    }
    bool attach(unsigned id, std::string_view address) {
        const auto split = address.find('#');
        auto* parent = widget(address.substr(0, split), split == address.npos ? std::string_view{} : address.substr(split + 1));
        return parent && attach(id, parent->id());
    }
    bool bind(unsigned id, const char* type, bool outgoing, std::string_view address) {
        WidgetLink link;
        if (!type || !find(id) || !link.parse(id, type, outgoing, address)) return false;
        auto& directory = storage_.directory();
        directory.sync = [](void* context, const WidgetNames& names) -> Status {
            for (const auto& link : names.links)
                if (!link.sync(*static_cast<WidgetTree*>(context)))
                    return fail("Incompatible UI binding: " + link.screen + "#" + link.key + "." + link.remoteType + "." + link.remoteField);
            return {};
        };
        directory.links.push_back(std::move(link));
        return true;
    }
    [[nodiscard]] Status setMaterial(const char* source) { return storage_.setMaterial(source); }
    void clear() {
        if (!storage_.clear()) return;
#if !ALPHA_PS1 || ALPHA_WIDGET_TWEENS
        tweens_.reset();
#endif
        layout_.saved = {};
#if ALPHA_EDITOR && !ALPHA_PS1
        initial_.clear();
        retiring_ = false;
#endif
    }
    int ordinal(unsigned id) { return storage_.ordinal(id); }
#if !ALPHA_PS1 || ALPHA_WIDGET_TWEENS
    bool tween(unsigned id, std::string_view key, double value) {
        if (!find(id)) return false;
        if (!tweens_) tweens_ = std::make_unique<std::vector<WidgetTween>>();
        auto& tracks = *tweens_;
        auto it = std::find_if(tracks.begin(), tracks.end(), [id](const auto& t) { return t.id == id; });
        if (it != tracks.end()) return it->set(key, value);
        WidgetTween track{.id=id};
        if (!track.set(key, value)) return false;
        tracks.push_back(track);
        return true;
    }
    [[nodiscard]] Status animate(float dt) {
        if (!tweens_) return {};
        if (!(dt >= 0 && dt < 86400)) return fail("Invalid UI animation time");
        unsigned keep{};
        for (auto& tween : *tweens_) {
            auto* item = find(tween.id);
            auto* rect = item ? item->getComponent<RectTransform>() : nullptr;
            if (!rect || tween.advance(*rect, dt)) continue;
            auto& destination = (*tweens_)[keep++];
            if (&destination != &tween) destination = tween;
        }
        if (!keep) tweens_.reset();
        else if (keep != tweens_->size()) tweens_->resize(keep);
        return {};
    }
#endif
#if !ALPHA_PS1
    const auto& layout() const { return layout_.saved; }
#endif

    template<class... Components>
    unsigned create(const Components&... components) requires (sizeof...(Components) > 0) {
        const auto id = create();
        if (!id) return 0;
        auto* object = find(id);
        if ((object->addComponent(components) && ...)) {
            if constexpr ((std::same_as<Components, RectTransform> || ...)) {
                if (storage_.acceptsParent(id, object->getComponent<RectTransform>()->parent)) return id;
            } else return id;
        }
        destroy(id);
        return 0;
    }

    bool component(unsigned id, const char* type, bool add) {
        if (type && !std::strcmp(type, "Column")) {
            if (!add || !layout_.canStart(size())) return false;
            if (!WidgetSchema::visit(find(id), "Canvas", true, [](auto&) { return true; })) return false;
            layout_.root = id;
            return true;
        }
        return WidgetSchema::visit(find(id), type, add, [](auto&) { return true; });
    }

    unsigned node(const char* type, unsigned parent) {
        if (!type) return 0;
        const bool rootOnly = !std::strcmp(type, "Canvas") || !std::strcmp(type, "Column");
        if (parent ? rootOnly || !access(parent) : !rootOnly && !Arrangement::accepts(type)) return 0;
        const auto id = create();
        if (!id) return 0;
        if (component(id, type, true)) {
            if (rootOnly) return id;
            auto* object = find(id);
            auto* rect = object->getComponent<RectTransform>();
            if (!rect && component(id, "RectTransform", true)) rect = object->getComponent<RectTransform>();
            if (rect) {
                rect->parent = parent;
                WidgetDefaults::prepareRow(layout_.root, *object, *rect);
                return id;
            }
        }
        destroy(id);
        return 0;
    }

#if ALPHA_EDITOR
    std::span<const WidgetStyle> previewStyles;
#endif
    bool applyStyle(std::string_view name, auto apply) const {
        if (name.empty() || name == "Original") return true;
        if (styled(name, apply)) return true;
#if ALPHA_EDITOR
        for (const auto& palette : previewStyles)
            if (palette.name == name) {
                apply(palette);
                return true;
            }
#endif
#if ALPHA_PROJECT_PALETTES
        if (const auto* palette = projectWidgetStyle(name)) {
            apply(*palette);
            return true;
        }
#endif
        return false;
    }

    struct StyleContext {
        std::string_view direct, inherited;
    };

    bool style(unsigned id, std::string_view theme, std::string_view local, std::string_view scope,
               StyleContext& branch) {
        if (!validScope(scope)) return false;
        if (local == "Inherit") local = {};
        const bool self = !local.empty() && appliesTo(scope, 0);
        if (!self && !local.empty() && !applyStyle(local, [](const auto&) {})) return false;
        if (!style(id, theme, self ? local : branch.direct)) return false;
        branch.direct = !local.empty() && appliesTo(scope, 1) ? local : branch.inherited;
        if (!local.empty() && appliesTo(scope, 2)) branch.inherited = local;
        return true;
    }

    bool style(unsigned id, std::string_view theme, std::string_view local = {}) {
        if (local == "Inherit") local = {};
        auto* object = find(id);
        if (!object) return false;
        if (!local.empty() && !applyStyle(theme, [](const auto&) {})) return false;
        return applyStyle(local.empty() ? theme : local, [&](const WidgetStyle& colors) {
            if (layout_.column && layout_.root == id)
                layout_.column->background = colors.tint(layout_.column->background, colors.background);
            GameCanvas::eachType([&]<class T> {
                if constexpr (requires(T& item) { colors.apply(item); })
                    if (auto* item = object->getComponent<T>()) colors.apply(*item);
            });
            if (auto* icon = object->getComponent<Icon>(); icon && (!icon->texture[0] || !local.empty()))
                icon->color = colors.tint(icon->color, colors.background);
        });
    }

    bool set(unsigned id, const char* type, const char* key, const char* text) {
        if (!text) return false;
        if (key && !std::strcmp(key, "readFrom")) return bind(id, type, false, text);
        if (key && !std::strcmp(key, "writeTo")) return bind(id, type, true, text);
        if (key && !std::strcmp(key, "attachTo")) return attach(id, text);
        if (key && !std::strcmp(key, "screen")) return find(id) && at(0)->id() == id && publish(text);
        auto length = std::strlen(text);
        double value{};
        return field(id, type, key, value, true, nullptr, &text, &length);
    }

    template<class T> requires std::is_arithmetic_v<T>
    bool set(unsigned id, const char* type, const char* key, T input) {
#if !ALPHA_PS1 || ALPHA_WIDGET_TWEENS
        if (key && std::string_view(key).starts_with("tween"))
            return !std::is_same_v<T, bool> && tween(id, key, input);
#endif
        double value = input;
        bool boolean = std::is_same_v<T, bool>;
        return field(id, type, key, value, true, &boolean, nullptr, nullptr);
    }

#if ALPHA_HAS_STATIC_REFLECTION
    bool field(unsigned id, const char* type, const char* key, double& value, bool write,
               bool* boolean, const char** text, std::size_t* length) {
        return WidgetProperties::field<WidgetSchema>(storage_, find(id), layout_.root, layout_.column, type, key, value, write, boolean, text, length);
    }
#else
    bool field(unsigned id, const char* type, const char* key, double& value, bool write,
               bool* boolean, const char** text, std::size_t* length);
#endif
};

}
#endif
