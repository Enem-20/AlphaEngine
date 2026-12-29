#pragma once

#if ALPHA_EDITOR && !ALPHA_PS1
#include <Alpha/Engine/WidgetTree.hpp>
#if ALPHA_HAS_STATIC_REFLECTION || ALPHA_DOCUMENT_FORMATS
#include <unordered_map>
#include <unordered_set>

namespace Alpha::Engine::UI {

// Both screens live at stable addresses until run returns. The caller then retires
// the old screens on success, or closes the candidates on failure.
class LiveWidgets {
    using Handles = GameCanvas::Handles;
    using Object = GameCanvas::Object;
    using Ids = std::unordered_map<unsigned, unsigned>;
    struct Change {
        WidgetTree* old;
        WidgetTree* next;
        std::string screen;
    };
    GameCanvas& canvas_;
    std::vector<Change> changes_;
    std::unordered_set<unsigned> retiring_;

    // Candidate scripts can change components and bindings on other screens.
    // Save those objects only for the duration of the reload. Keep their original
    // IDs and pointers alive, including when a candidate adds a component.
    class Checkpoint {
        struct Directory {
            Handles* tree;
            bool accessed;
            std::unique_ptr<WidgetNames> names;
        };
        GameCanvas::Page saved_;
        std::vector<std::pair<Object*, Object*>> objects_;
        std::vector<Directory> directories_;
        Pixels viewport_;
        unsigned focus_;

        static bool copy(Object& to, const Object& from) {
            to.setActive(from.active());
            return !GameCanvas::anyType([&]<class T> {
                auto* value = from.getComponent<T>();
                auto* current = to.getComponent<T>();
                if (value && !current) return !to.addComponent(*value);
                if (value) *current = *value;
                else if (current) (void)to.removeComponent<T>();
                return false;
            });
        }
    public:
        bool capture(GameCanvas& canvas, const std::unordered_set<Handles*>& excluded) {
            viewport_ = canvas.viewport();
            focus_ = canvas.focus();
            for (auto* tree = canvas.trees_; tree; tree = tree->next) {
                if (excluded.contains(tree)) continue;
                directories_.push_back({tree, tree->accessed,
                    tree->names ? std::make_unique<WidgetNames>(*tree->names) : nullptr});
            }
            bool ok = true;
            canvas.page_.eachObject([&](Object& object) {
                if (!ok || !canvas.findObject(object.id())) return;
                auto* saved = saved_.createObject();
                ok = saved && copy(*saved, object);
                if (ok) {
                    objects_.emplace_back(&object, saved);
                    canvas.positions_[GameCanvas::Page::slot(object.id())].locked = true;
                }
            });
            return ok;
        }
        void finish(GameCanvas& canvas, bool commit) {
            for (auto [object, saved] : objects_) {
                canvas.positions_[GameCanvas::Page::slot(object->id())].locked = false;
                if (!commit) (void)copy(*object, *saved);
            }
            if (commit) return;
            canvas.setViewport(viewport_);
            canvas.requestFocus(focus_);
            for (auto& state : directories_) {
                state.tree->accessed = state.accessed;
                state.tree->names = std::move(state.names);
                if (!state.tree->names) state.tree->removing = nullptr;
            }
        }
    };

    static Handles& handles(WidgetTree& tree) { return tree.storage_.tree_; }

    static void match(const Change& change, Ids& ids) {
        const auto& old = handles(*change.old);
        const auto& next = handles(*change.next);
        if (old.count && next.count) ids.emplace(old.ids[0], next.ids[0]);
        if (!old.names || !next.names) return;
        for (const auto& entry : old.names->entries_)
            if (const auto id = next.names->lookup(entry.key)) ids[entry.id] = id;
    }

    // Respect intentional edits to the declared value. Only live changes made
    // since the previous mount should carry over to the replacement.
    void values(const Change& change, const Ids& ids) {
        std::unordered_map<unsigned, WidgetTree::InitialValue> sliders, bars;
        for (const auto& field : change.old->initial_) {
            auto it = ids.find(field.id);
            if (it != ids.end()) (field.slider ? sliders : bars).emplace(it->second, field);
        }
        for (const auto& field : change.next->initial_) {
            auto& initial = field.slider ? sliders : bars;
            auto it = initial.find(field.id);
            if (it == initial.end() || it->second.value != field.value) continue;
            auto* item = change.next->find(field.id);
            auto* old = canvas_.page_.findObject(it->second.id);
            if (!item || !old) continue;
            auto transfer = [&]<class T> {
                auto* live = old->getComponent<T>();
                auto* replacement = item->getComponent<T>();
                if (live && replacement && replacement->value == field.value)
                    replacement->value = live->value;
            };
            if (field.slider) transfer.template operator()<Slider>();
            else transfer.template operator()<ProgressBar>();
        }
    }

    Status reconnect(const Ids& ids) {
        auto translate = [&](unsigned id) {
            auto it = ids.find(id);
            return it != ids.end() ? it->second : retiring_.contains(id) ? 0u : id;
        };
        // Existing guests follow their host's widget by key. Unmatched hosts
        // detach their guests just like a normal screen removal.
        std::vector<std::pair<unsigned, unsigned>> moves;
        canvas_.page_.eachObject([&](Object& item) {
            if (retiring_.contains(item.id())) return;
            auto* rect = item.getComponent<RectTransform>();
            if (!rect || !rect->parent || rect->parent > ~0u || !retiring_.contains(unsigned(rect->parent))) return;
            moves.emplace_back(item.id(), translate(unsigned(rect->parent)));
            rect->parent = 0;
        });
        for (const auto& change : changes_) {
            if (!change.old) continue;
            for (unsigned i = 0; i < change.old->size(); ++i) {
                const auto id = handles(*change.old).ids[i];
                auto* old = canvas_.page_.findObject(id)->getComponent<RectTransform>();
                if (!old || !old->parent || old->parent > ~0u || !ids.contains(id)) continue;
                const auto parent = unsigned(old->parent);
                if (!canvas_.page_.findObject(parent)) continue;
                const auto at = canvas_.position(parent);
                if (at < change.old->size() && handles(*change.old).ids[at] == parent) continue;
                const auto child = translate(id);
                auto* now = canvas_.findObject(child)->getComponent<RectTransform>();
                if (!now || !now->parent || change.next->find(unsigned(now->parent)))
                    moves.emplace_back(child, translate(parent));
            }
        }
        for (auto [child, parent] : moves)
            if (parent && !canvas_.reparent(child, parent)) return fail("Could not restore UI attachment");
        canvas_.requestFocus(translate(canvas_.focus()));
        return {};
    }

    Status migrate() {
        Ids ids;
        for (auto& change : changes_) {
            if (!change.old) continue;
            if (!change.screen.empty() && !handles(*change.next).published() &&
                !change.next->publish(change.screen)) return fail("Duplicate UI screen: " + change.screen);
            match(change, ids);
            values(change, ids);
        }
        if (auto result = reconnect(ids); !result) return result;
        for (auto* tree = canvas_.trees_; tree; tree = tree->next) {
            if (!tree->names || !tree->names->sync || !canvas_.writable(*tree)) continue;
            if (auto status = tree->names->sync(tree->context, *tree->names); !status) return status;
        }
        return {};
    }

public:
    explicit LiveWidgets(GameCanvas& canvas) : canvas_(canvas) {}
    void replace(WidgetTree* old, WidgetTree& next) { changes_.push_back({old, &next, {}}); }
    void replace(WidgetTree& old, WidgetTree& next) { replace(&old, next); }

    [[nodiscard]] Status run(auto&& load) {
        if (canvas_.creations_.active()) return fail("UI transaction already in progress");
        std::unordered_set<Handles*> excluded;
        for (const auto& change : changes_) {
            if (!change.next->empty() || handles(*change.next).published()) return fail("Expected an empty UI candidate");
            for (auto* tree : {change.old, change.next})
                if (tree && (&tree->storage_.canvas() != &canvas_ || !excluded.insert(&handles(*tree)).second))
                    return fail("Invalid UI replacement");
        }
        retiring_.clear();
        for (auto& change : changes_) {
            change.next->retiring_ = false;
            if (!change.old) continue;
            auto& old = handles(*change.old);
            for (unsigned i = 0; i < old.count; ++i) retiring_.insert(old.ids[i]);
            if (old.names) change.screen.swap(old.names->screen_);
        }
        Checkpoint checkpoint;
        auto result = canvas_.creations_.run(canvas_, [&]() -> Status {
            if (!checkpoint.capture(canvas_, excluded)) return fail("Cannot snapshot UI");
            auto status = load();
            if (status) status = migrate();
            // Bulk release avoids repeatedly walking each branch in the journal.
            if (!status)
                for (auto& change : changes_) change.next->clear();
            return status;
        }, {nullptr, this, [](const void* context, unsigned id) {
            return static_cast<const LiveWidgets*>(context)->retiring_.contains(id);
        }});
        for (auto& change : changes_) {
            if (!result && change.old && handles(*change.old).names)
                change.screen.swap(handles(*change.old).names->screen_);
            if (auto* retired = result ? change.old : change.next) retired->retiring_ = true;
        }
        checkpoint.finish(canvas_, result.has_value());
        return result;
    }
};

}
#endif
#endif
