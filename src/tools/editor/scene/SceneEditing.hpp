#pragma once
#include "SceneController.hpp"
#include "SceneEdits.hpp"
#include "ObjectTree.hpp"
#include "ScenePreview.hpp"

namespace Editor {
struct SceneEditing {
    Document& document;
    SceneEdits edits;
    SceneController view;
    ObjectTree tree;
    ScenePreview preview;

    SceneEditing(Document& doc, Surface& ui, int root = -1)
        : document(doc), edits{doc, root}, view(doc, ui) {}
    bool dragging() const { return view.transform.dragging() || view.canvasView.dragging(); }
    void select(std::vector<int> indices, int active, int anchor) {
        if (edits.hiddenId >= 0) {
            const auto& objects = document.edit.scene().objects;
            auto hidden = [&](int i) { return unsigned(i) < objects.size() && objects[i].id == edits.hiddenId; };
            std::erase_if(indices, hidden);
            if (hidden(active)) active = indices.empty() ? -1 : indices.back();
            if (hidden(anchor)) anchor = active;
        }
        view.transform.cancel();
        view.canvasView.cancel();
        preview.clearSelection();
        document.edit.select(std::move(indices), active, anchor);
    }
};
}
