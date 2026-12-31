#pragma once
#include "AssetMovePlan.hpp"
#include "SceneReferenceEdits.hpp"

namespace Editor {
class AssetIndex {
    AssetWatch assetWatch_;
    std::string indexError_;
public:
    bool changed() { return assetWatch_.changed(); }
    bool update(auto& files, bool automatic, auto&& apply, auto&& onError) {
        AssetMovePlan plan;
        AssetRegistry next;
        auto& model = files.model();
        auto status = plan.inspect(model.root(), next, files.deleted(), &assetWatch_);
        if (status) status = apply(model, plan);
        if (!status) {
            assetWatch_.retry();
            if (!automatic || status.error() != indexError_) {
                indexError_ = status.error();
                onError(std::move(status));
            }
            return false;
        }
        indexError_.clear();
        files.indexed();
        return true;
    }
};

struct ProjectAssets {
    using Path = std::filesystem::path;

    static Status synchronize(const Path& root, AssetRegistry& registry) {
        AssetMovePlan plan;
        AssetRegistry next;
        if (auto status = plan.inspect(root, next); !status) return status;
        ProjectTreeModel model(next.root());
        if (auto status = plan.commit(model); !status) return status;
        plan.accepted(next);
        registry = std::move(next);
        return {};
    }
    static Status synchronize(const Path& root) {
        AssetRegistry registry;
        return synchronize(root, registry);
    }

    static Status relocate(ProjectTreeModel& model, FileMoves::Batch moves, Document& document, auto& scripts,
                           auto&& blocked, auto&& accepted) {
        AssetMovePlan plan;
        if (auto status = plan.prepare(model.root(), moves); !status) return status;
        return apply(model, plan, document, scripts, blocked, accepted);
    }
    static Status apply(ProjectTreeModel& model, AssetMovePlan& plan, Document& document, auto& scripts,
                        auto&& blocked, auto&& accepted) {
        for (const auto& [from, to] : plan.moves())
            if (blocked(from) || (plan.external() ? blocked(to) || scripts.modified(to) : scripts.modified(from)))
                return fail("Finish editing " + from.filename().string() + " before moving");
        for (const auto& edit : plan.changes())
            if (blocked(edit.path) || scripts.modified(edit.path))
                return fail("Save " + edit.path.filename().string() + " before updating its references");
        if (auto status = scripts.validateProjectChanges(plan.changes(), ProjectChangeDirection::Replace); !status)
            return status;
        std::optional<SceneReferenceEdits> scene;
        if (auto* links = plan.links()) {
            for (const auto& [path, draft] : scripts.drafts()) {
                const auto file = path.lexically_relative(model.root()).generic_string();
                auto result = links->rewriteChanged(file, draft);
                if (!result || *result) return fail("Save the draft before updating references in " + file);
            }
            scene.emplace(*links, model.root(), plan.changes());
            if (auto status = scene->prepare(document); !status) return status;
        }
        if (auto status = plan.commit(model); !status) return status;
        if (scene) scene->accept(document);
        scripts.acceptRelocation([&](const Path& file) {
            return FileMoves::destination(plan.moves(), file);
        }, plan.changes());
        accepted(plan);
        return {};
    }
};
}
