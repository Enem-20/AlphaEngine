#pragma once
#include "ContextMenu.hpp"
#include "FileActions.hpp"
#include <array>

namespace Editor::Vcs {
// The project browser, inspector and changes panel all hand the same
// intent to VersionStudio. Only the latter can confirm a server write.
class RevisionMenu {
    using A = FileAction;
    using Menu = ContextMenu<A>;
    Menu menu_;
  public:
    void open(int x, int y) { menu_.open(x, y); }
    bool active() const { return menu_.active(); }
    void close() { menu_.close(); }

    struct Options {
        bool single{true}, changes{}, canWrite{true}, numbered{}, hasFiles{true};
        bool draft{};
    };
    A draw(Surface& ui, const Alpha::Engine::Window* window, Options options) {
        if (!active()) return {};
        const bool write = options.canWrite && options.hasFiles;
        const Menu::Item actions[] {
            {"View local draft", {}, A::Drafts, options.draft},
            {"Compare / History", {}, A::Compare, options.single && options.hasFiles},
            {"Check out", {}, A::Checkout, write},
            {"Check out + lock submit", {}, A::Lock, write},
            {"Unlock submit", {}, A::Unlock, write},
            {"Exclusive checkout (+l)...", {}, A::Exclusive, write},
            {"Reconcile...", {}, A::Reconcile, write},
            {"Revert, keep local files...", {}, A::Unopen, write},
            {"Revert to synced revision...", {}, A::Revert, write},
            {"Move to default...", {}, A::DefaultList, write},
            {"Review changelist", {}, A::Review, options.numbered},
            {"Clean ignored adds...", {}, A::IgnoredAdds, options.canWrite}
        };
        auto items = std::span(actions).first(options.changes ? std::size(actions) : std::size(actions) - 2);
        return menu_.draw(ui, window, items.subspan(options.draft ? 0 : 1), 270);
    }
};
} // namespace Editor::Vcs
