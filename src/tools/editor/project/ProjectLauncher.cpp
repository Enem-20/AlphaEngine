#include "ProjectLauncher.hpp"
#include "ProjectBrowser.hpp"
#include "ScrollBar.hpp"
#include "TextInput.hpp"
#include "ThemePreference.hpp"
#include "RecentProjects.hpp"
#include <Alpha/Engine/GameLoop.hpp>
#include <future>
#include <iostream>
#include <optional>

namespace Editor {
namespace {
using Path = std::filesystem::path;

class ProjectPicker {
    struct RecentLabel {
        std::string name, parent;
    };
    ProjectBrowser browser_;
    RecentProjects recent_;
    std::vector<RecentLabel> labels_;
    int labelWidth_{};
    TextInput input_;
    CodeDocument address_;
    std::string location_, error_;
    bool focused_{true};
    int left_{}, firstFolder_{}, firstRecent_{};
    ScrollBar foldersBar_, recentBar_;
    Path selected_;

    bool browse(const Path& path) {
        if (auto s = browser_.visit(path); !s) {
            address_ = {};
            address_.text = ProjectBrowser::display(path);
            address_.move(address_.text.size());
            error_ = s.error();
            return false;
        }
        location_ = ProjectBrowser::display(browser_.directory());
        address_ = {};
        address_.text = location_;
        address_.move(location_.size());
        firstFolder_ = left_ = 0;
        foldersBar_.cancel();
        error_.clear();
        return true;
    }

    void accept() {
        if (!browse(browser_.resolve(address_.text))) return;
        if (browser_.isProject()) selected_ = browser_.directory();
    }

    void keyboard(Window* window) {
        for (auto& event : input_.take(window)) {
            auto key = event.key.scancode;
            if (key == Key::L && hasModifier(event.key.mod, KeyModifier::Control)) {
                focused_ = true;
                address_.move(0);
                address_.move(address_.text.size(), true);
            } else if (key == Key::Enter || key == Key::NumpadEnter) {
                if (!event.key.repeat) accept();
                return;
            } else if (focused_) {
                error_.clear();
                if (!event.text.empty())
                    TextInput::insert(address_, std::move(event.text), true);
                else if (auto s = TextInput::edit(address_, event.key, window, true); !s)
                    error_ = s.error();
            }
        }
    }

    void formatRecents(int width) {
        if (width == labelWidth_) return;
        labelWidth_ = width;
        labels_.clear();
        for (const auto& path : recent_.paths()) {
            auto parent = ProjectBrowser::display(path.parent_path());
            // Keep the end visible so similarly named projects can be distinguished.
            const auto limit = std::size_t(std::max(8, (width - 28) / 8));
            if (parent.size() > limit) {
                auto start = parent.size() - limit + 3;
                while (start < parent.size() && (parent[start] & 0xc0) == 0x80)
                    ++start;
                parent = "..." + parent.substr(start);
            }
            labels_.push_back({ProjectBrowser::display(path.filename()), std::move(parent)});
        }
    }

    void recents(Surface& ui, Box box) {
        constexpr int height = 55;
        formatRecents(box.w);
        ui.text({box.x, box.y - 34, box.w, 28}, "Recent projects", Palette::heading);
        ui.fill(box, Palette::panel);
        int count = int(recent_.paths().size()), rows = box.h / height;
        firstRecent_ += ui.scroll(box);
        recentBar_.vertical(ui, box, rows, count, firstRecent_);
        for (int i = firstRecent_; i < std::min(count, firstRecent_ + rows); ++i) {
            const auto& path = recent_.paths()[i];
            Box row{box.x, box.y + (i - firstRecent_) * height, box.w - 10, height};
            Box remove{row.x + row.w - 28, row.y + 6, 24, 22};
            if (ui.hover(row)) {
                ui.fill(row, Palette::hover);
                ui.cursor(row, CursorShape::Hand);
                if (ui.button(remove, "x")) {
                    if (auto s = recent_.forget(path); !s) error_ = s.error();
                    labelWidth_ = 0;
                    return;
                }
            }
            ui.text({row.x + 12, row.y + 4, row.w - 44, 22}, labels_[i].name);
            ui.text({row.x + 12, row.y + 25, row.w - 18, 22}, labels_[i].parent, Palette::muted);
            ui.separator({row.x, row.y + height - 1, row.w, 1});
            if (ui.click(row)) {
                if (browse(path)) {
                    if (browser_.isProject())
                        selected_ = browser_.directory();
                    else
                        error_ = "This folder no longer contains game.features.cmake.";
                }
                return;
            }
        }
    }

    void folders(Surface& ui, Box box) {
        constexpr int height = 35;
        const auto& folders = browser_.folders();
        ui.text({box.x, box.y - 34, box.w, 28}, "Folders", Palette::heading);
        ui.fill(box, Palette::panel);
        const int count = int(folders.size()), rows = box.h / height;
        firstFolder_ += ui.scroll(box);
        foldersBar_.vertical(ui, box, rows, count, firstFolder_);
        if (!count) ui.text(box, "No subfolders", Palette::muted, true);
        for (int i = firstFolder_; i < std::min(count, firstFolder_ + rows); ++i) {
            const auto& entry = folders[i];
            Box row{box.x, box.y + (i - firstFolder_) * height, box.w - 10, height};
            if (ui.hover(row)) ui.fill(row, Palette::hover);
            ui.cursor(row, CursorShape::Hand);
            const int x = row.x + 12, y = row.y + 12;
            const auto tint = entry.project ? Palette::heading : Palette::muted;
            ui.fill({x, y - 2, 7, 3}, tint);
            ui.fill({x, y, 15, 11}, tint);
            ui.text({x + 24, row.y, row.w - (entry.project ? 138 : 65), height}, entry.name);
            if (entry.project) {
                if (ui.button({row.x + row.w - 95, row.y + 4, 90, height - 8}, "Open", true)) {
                    if (browse(entry.path) && browser_.isProject()) selected_ = browser_.directory();
                    return;
                }
            } else
                ui.text({row.x + row.w - 26, row.y, 22, height}, ">", Palette::muted, true);
            if (ui.click(row)) {
                browse(entry.path);
                return;
            }
        }
    }

  public:
    ProjectPicker() {
        browse(ProjectBrowser::initial());
        if (auto s = recent_.load(); !s) std::cerr << s.error() << '\n';
    }

    void failed() { error_ = "Cannot build the game module. Check the build output and try again."; }

    Result<Path> frame(Surface& ui, Window* window) {
        const int margin = ui.width < 600 ? 12 : 26;
        const int width = ui.width - margin * 2;
        const int bottom = ui.height - 60;
        Box field{margin + 120, 72, width - 120, 34};
        if (ui.mouse.pressed) focused_ = ui.hover(field);
        if (auto s = input_.listen(focused_, window); !s) return fail(s.error());
        if (!ui.gestures.files.empty())
            browse(browser_.resolve(ui.gestures.files.front().path));
        else
            keyboard(window);
        ui.textWithFont({margin, 12, width, 44}, "Open project", Palette::text, "", 25);
        if (width > 485)
            ui.text({ui.width - margin - 216, 17, 216, 34}, "Ctrl+L    Enter a folder path", Palette::muted);
        if (ui.button({margin, 72, 50, 34}, "Up")) browse(browser_.directory().parent_path());
        if (ui.button({margin + 56, 72, 58, 34}, "Home")) browse(ProjectBrowser::home());
        TextInput::field(ui, field, address_, left_, focused_, "Project folder");
        const int recentWidth = recent_.paths().empty() || width < 535 ? 0 : std::min(330, width * 2 / 5);
        const int offset = recentWidth ? recentWidth + 20 : 0;
        const int height = std::max(0, bottom - 166);
        if (recentWidth) recents(ui, {margin, 151, recentWidth, height});
        folders(ui, {margin + offset, 151, width - offset, height});
        const bool typed = address_.text != location_;
        const bool project = browser_.isProject() && !typed;
        Box status{margin, bottom, width - 152, 36};
        if (!error_.empty())
            ui.text(status, error_, Palette::error);
        else if (project)
            ui.text(status, "Project found   /   " + ProjectBrowser::display(browser_.directory().filename()),
                    Palette::success);
        else
            ui.text(status, "Drop a project folder here or browse to game.features.cmake.", Palette::secondary);
        if (ui.button({ui.width - margin - 140, bottom, 140, 36}, typed ? "Go to path" : "Open project",
                      project || typed, project || typed))
            accept();
        return std::exchange(selected_, Path{});
    }
};
} // namespace

Result<bool> launchProjects(const char* executable, Game::Launch options,
                            const std::function<bool(const Path&)>& prepare) {
    auto& config = options.config;
    config.width = 920;
    config.height = 560;
    config.windowTitle = "AlphaEditor - Projects";
    config.fullscreen = false;
    config.maxFps = 60;
    config.workers = 1;
    auto directory = executableDirectory(executable);
    if (!directory) return fail(directory.error());
    config.assetRoot = *directory / "assets";
    auto game = Game::create(executable, config);
    if (!game) return fail(game.error());
    Surface ui(*game);
    ui.preset = &editorThemes[ThemePreference{}.load()].colors;
    ui.requestedScale = ThemePreference{}.loadScale();
    ProjectPicker picker;
    std::future<bool> building;
    bool opened = false;
    std::string projectName;
    std::optional<CursorShape> cursor;
    auto result = Game::loop(*game, options, [&](float dt) -> Status {
        auto window = game->windows().main();
        auto* main = window ? &*window : nullptr;
        ui.begin(main, 600, 360);
        ui.fill({0, 0, ui.width, ui.height}, Palette::background);
        if (building.valid()) {
            ui.textWithFont({12, ui.height / 2 - 48, ui.width - 24, 40}, projectName, Palette::heading, "", 23, true);
            ui.text({12, ui.height / 2, ui.width - 24, 32}, "Preparing assets and building the game module...",
                    Palette::secondary, true);
            if (building.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
                opened = building.get();
                if (opened)
                    game->requestQuit();
                else
                    picker.failed();
            }
        } else if (main && main->isKeyPressed(Key::Escape))
            game->requestQuit();
        else {
            auto path = picker.frame(ui, main);
            if (!path) return fail(path.error());
            if (!path->empty()) {
                projectName = ProjectBrowser::display(path->filename());
                building = std::async(std::launch::async, std::cref(prepare), std::move(*path));
            }
        }
        // Only the focused window owns the system cursor. Offscreen windows
        // can receive input without a system cursor, just like the workspace.
        if (!main || !main->isFocused()) cursor.reset();
        else if (cursor != ui.cursor()) {
            if (auto s = main->setCursor(ui.cursor()); !s) return s;
            cursor = ui.cursor();
        }
        if (auto s = ui.finish(); !s) return s;
        return game->tick(dt);
    });
    if (building.valid()) building.wait();
    auto stopped = game->shutdown();
    if (!result) return fail(result.error());
    if (!stopped) return fail(stopped.error());
    return opened;
}
} // namespace Editor
