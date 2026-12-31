#include "DiffView.hpp"
#include "DiffViewStyle.hpp"
#include "ThemePreference.hpp"
#include <Alpha/Engine/GameLoop.hpp>
#include <Alpha/Engine/SaveFile.hpp>
#include <Alpha/Contracts/IO.hpp>

namespace Editor::Vcs {
void DiffView::load(const std::filesystem::path& file, std::string a, std::string b) {
    source_ = {std::move(a), std::move(b)};
    auto& [before, after] = source_;
    sizes_ = std::to_string(before.size()) + " B   /   " + std::to_string(after.size()) + " B";
    if (before == after) sizes_ += "    Identical";
    warning_.clear();
    auto visual = [&]<class T>() {
        if (!T::supports(file)) return false;
        auto status = view_.emplace<T>().load(file, before, after);
        if (!status) warning_ = status.error();
        return bool(status);
    };
    if (visual.operator()<ImageDiff>() || visual.operator()<ModelDiff>()) return;
    view_.emplace<TextDiff>().load(before, after);
}
void DiffView::draw(Surface& ui, GameFrame& frame, Box area) {
    if (!warning_.empty()) {
        ui.text({area.x + 8, area.y, area.w - 16, 26}, warning_, Palette::warning);
        area.y += 28;
        area.h -= 28;
    }
    if (area.h < 80 || area.w < 220) return;
    std::visit(
        [&](auto& value) {
            if constexpr (requires { value.draw(ui, frame, area); })
                value.draw(ui, frame, area);
            else
                value.draw(ui, area);
        },
        view_);
}

namespace {
Result<std::string> readSnapshot(const std::filesystem::path& file) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(file, ec) || std::filesystem::file_size(file, ec) > 64ull * 1024 * 1024 || ec)
        return fail("Expected a local file up to 64 MiB");
    return readDocumentFile(file);
}
} // namespace
int externalDiff(int argc, char** argv) {
    // No project discovery, module loading, asset sync or user script execution
    // when started with temporary snapshots from P4V or git difftool.
    if (argc < 4) {
        Alpha::IO::err() << "Usage: AlphaEditor --diff <left> <right> [--as name.ext]\n";
        return 1;
    }
    std::filesystem::path left(argv[2]), right(argv[3]), kind = left;
    if (!ModelDiff::supports(left) && !ImageDiff::supports(left)) kind = right;
    auto a = readSnapshot(left), b = readSnapshot(right);
    if (!a || !b) {
        Alpha::IO::err() << (a ? b.error() : a.error()) << '\n';
        return 1;
    }
    char* executable = argv[0];
    argv[3] = executable;
    auto launch = Game::parseLaunch(argc - 3, argv + 3, "AlphaEditor Diff",
                                    [&](std::string_view flag, int& i, int size, char** args) -> Status {
                                        if (flag == "--as" && i + 1 < size) {
                                            kind = args[++i];
                                            return {};
                                        }
                                        return fail("Expected --as name.ext or an editor launch option");
                                    });
    if (!launch) {
        Alpha::IO::err() << launch.error() << '\n';
        return 1;
    }
    DiffView view;
    view.load(kind, std::move(*a), std::move(*b));
    if (!view.warning().empty()) Alpha::IO::err() << view.warning() << '\n';
    Alpha::IO::out() << view.sizes() << '\n';
    auto& config = launch->config;
    config.width = 1360;
    config.height = 810;
    config.windowTitle = "AlphaEditor   /   Compare";
    config.maxFps = 90;
    std::error_code ec;
    auto folder = std::filesystem::canonical(executable, ec);
    if (!ec) config.assetRoot = folder.parent_path() / "assets";
    auto game = Game::create(executable, config);
    if (!game) {
        Alpha::IO::err() << game.error() << '\n';
        return 1;
    }
    Surface ui(*game);
    ui.requestedScale = ThemePreference{}.loadScale();
    auto result = Game::loop(*game, *launch, [&](float dt) -> Status {
        auto window = game->windows().main();
        if (window && window->isKeyPressed(Key::Escape)) game->requestQuit();
        ui.begin(window ? &*window : nullptr);
        int half = ui.width / 2;
        ui.fill({0, 0, ui.width, 60}, Palette::panel);
        diff_style::heading(ui, {0, 2, half - 1, 26}, false, "A     " + left.filename().string());
        diff_style::heading(ui, {half, 2, half, 26}, true, "B     " + right.filename().string());
        ui.text({12, 29, ui.width - 16, 25}, view.sizes(), Palette::text);
        view.draw(ui, game->draw(), {0, 60, ui.width, ui.height - 60});
        if (auto s = ui.finish(); !s) return s;
        return game->tick(dt);
    });
    auto stopped = game->shutdown();
    if (!result || !stopped) {
        Alpha::IO::err() << (result ? stopped.error() : result.error()) << '\n';
        return 1;
    }
    return 0;
}
} // namespace Editor::Vcs
