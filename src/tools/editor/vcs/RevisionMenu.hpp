#pragma once
#include "ContextMenu.hpp"
#include "FileActions.hpp"
#include <array>

namespace Editor::Vcs {
template<class Local> struct ContextCommand {
    Local local{};
    FileAction revision{};
    constexpr ContextCommand() = default;
    constexpr ContextCommand(Local action) : local(action) {}
    constexpr ContextCommand(FileAction action) : revision(action) {}
};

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
        auto visible(const auto& commands) const {
            const auto size = commands.size();
            return std::span(commands).first(changes ? size : size - 2).subspan(draft ? 0 : 1);
        }
    };
    template<class Command> static auto commands(Options options) {
        const bool write = options.canWrite && options.hasFiles;
        return std::to_array<typename ContextMenu<Command>::Item>({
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
        });
    }
    A draw(Surface& ui, const Alpha::Engine::Window* window, Options options) {
        if (!active()) return {};
        const auto list = commands<A>(options);
        return menu_.draw(ui, window, options.visible(list), 270);
    }
};
} // namespace Editor::Vcs
