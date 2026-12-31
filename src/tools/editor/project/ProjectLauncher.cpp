#include "ProjectLauncher.hpp"
#include "ProjectBrowser.hpp"
#include "ProjectBuild.hpp"
#include "ProjectCreation.hpp"
#include "ScrollBar.hpp"
#include "TextInput.hpp"
#include "ThemePreference.hpp"
#include "RecentProjects.hpp"
#include <Alpha/Engine/GameLoop.hpp>
#include <future>
#include <Alpha/Contracts/IO.hpp>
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
    enum class Focus { None, Address, Name };
    Focus focus_ = Focus::Address;
    CodeDocument address_, name_;
    std::string location_, error_;
    bool creating_{};
    ProjectCreation::Template layout_ = ProjectCreation::Template::Levels;
    int left_{}, nameLeft_{}, firstFolder_{}, firstRecent_{};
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
        if (!creating_) {
            if (browser_.isProject()) selected_ = browser_.directory();
            return;
        }
        if (focus_ == Focus::Address) {
            focus_ = Focus::Name;
            return;
        }
        if (auto s = ProjectCreation::validate(name_.text); !s) {
            error_ = s.error();
            focus_ = Focus::Name;
            return;
        }
        selected_ = browser_.directory() / name_.text;
    }

    void mode(bool create) {
        creating_ = create;
        error_.clear();
        focus_ = create ? Focus::Name : Focus::Address;
        if (create) {
            if (name_.text.empty()) name_.text = "MyGame";
            name_.move(0);
            name_.move(name_.text.size(), true);
        }
    }

    void keyboard(Window* window) {
        for (auto& event : input_.take(window)) {
            auto key = event.key.scancode;
            if (key == Key::L && hasModifier(event.key.mod, KeyModifier::Control)) {
                focus_ = Focus::Address;
                address_.move(0);
                address_.move(address_.text.size(), true);
            } else if (creating_ && key == Key::Tab) {
                focus_ = focus_ == Focus::Name ? Focus::Address : Focus::Name;
            } else if (key == Key::Enter || key == Key::NumpadEnter) {
                if (!event.key.repeat) accept();
                return;
            } else if (focus_ != Focus::None) {
                error_.clear();
                auto& field = focus_ == Focus::Name ? name_ : address_;
                if (!event.text.empty())
                    TextInput::insert(field, std::move(event.text), true);
                else if (auto s = TextInput::edit(field, event.key, window, true); !s)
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
        ui.text({box.x, box.y - 34, box.w, 28}, creating_ ? "Choose a parent folder" : "Folders", Palette::heading);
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
            const bool open = entry.project && !creating_;
            ui.text({x + 24, row.y, row.w - (open ? 138 : 65), height}, entry.name);
            if (open) {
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
        if (auto s = recent_.load(); !s) Alpha::IO::err() << s.error() << '\n';
    }

    bool creating() const { return creating_; }
    auto layout() const { return layout_; }
    void cancel() { mode(false); }
    void failed(std::string error) { error_ = std::move(error); }
    void created(const Path& path) {
        mode(false);
        browse(path);
    }

    Result<Path> frame(Surface& ui, Window* window) {
        const int margin = ui.width < 600 ? 12 : 26;
        const int width = ui.width - margin * 2;
        const int bottom = ui.height - 60;
        Box field{margin + 120, 72, width - 120, 34};
        Box name{margin + 120, 118, width - 318, 34};
        if (ui.mouse.pressed)
            focus_ = ui.hover(field) ? Focus::Address : creating_ && ui.hover(name) ? Focus::Name : Focus::None;
        if (auto s = input_.listen(focus_ != Focus::None, window); !s) return fail(s.error());
        if (!ui.gestures.files.empty())
            browse(browser_.resolve(ui.gestures.files.front().path));
        else
            keyboard(window);
        if (ui.button({ui.width - margin - 140, 17, 140, 34}, creating_ ? "Back" : "New project", !creating_))
            mode(!creating_);
        ui.textWithFont({margin, 12, width - 148, 44}, creating_ ? "New project" : "Open project", Palette::text, "", 25);
        if (width > 575)
            ui.text({ui.width - margin - 368, 17, 216, 34}, "Ctrl+L    Enter a folder path", Palette::muted);
        if (ui.button({margin, 72, 50, 34}, "Up")) browse(browser_.directory().parent_path());
        if (ui.button({margin + 56, 72, 58, 34}, "Home")) browse(ProjectBrowser::home());
        TextInput::field(ui, field, address_, left_, focus_ == Focus::Address,
                         creating_ ? "Parent folder" : "Project folder");
        const Box action{ui.width - margin - 140, bottom, 140, 36};
        Box status{margin, bottom, width - 152, 36};
        if (creating_) {
            using Template = ProjectCreation::Template;
            ui.text({margin, name.y, 115, name.h}, "Project name", Palette::heading);
            TextInput::field(ui, name, name_, nameLeft_, focus_ == Focus::Name, "MyGame");
            if (ui.button({ui.width - margin - 186, name.y, 90, name.h}, "Levels", layout_ == Template::Levels))
                layout_ = Template::Levels;
            if (ui.button({ui.width - margin - 90, name.y, 90, name.h}, "Empty", layout_ == Template::Empty))
                layout_ = Template::Empty;
            ui.text({margin, 155, width, 28}, layout_ == Template::Levels ?
                        "Sample scenes: Harbor and Beacon (2D), Lookout (3D)." :
                        "Start with one blank scene.", Palette::secondary);
            folders(ui, {margin, 222, width, std::max(0, bottom - 237)});
            if (!error_.empty()) ui.text(status, error_, Palette::error);
            else if (auto s = ProjectCreation::validate(name_.text); !s) ui.text(status, s.error(), Palette::muted);
            else ui.text(status, "New folder: " + name_.text, Palette::secondary);
            if (ui.button(action, "Create and open", true)) accept();
            return std::exchange(selected_, Path{});
        }
        const int recentWidth = recent_.paths().empty() || width < 535 ? 0 : std::min(330, width * 2 / 5);
        const int offset = recentWidth ? recentWidth + 20 : 0;
        const int height = std::max(0, bottom - 166);
        if (recentWidth) recents(ui, {margin, 151, recentWidth, height});
        folders(ui, {margin + offset, 151, width - offset, height});
        const bool typed = address_.text != location_;
        const bool project = browser_.isProject() && !typed;
        if (!error_.empty())
            ui.text(status, error_, Palette::error);
        else if (project)
            ui.text(status, "Project found   /   " + ProjectBrowser::display(browser_.directory().filename()),
                    Palette::success);
        else
            ui.text(status, "Drop a project folder here or browse to game.features.cmake.", Palette::secondary);
        if (ui.button(action, typed ? "Go to path" : "Open project",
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
    std::future<Status> generating;
    std::future<bool> building;
    bool opened = false, newProject = false;
    Path pending;
    std::string projectName;
    std::optional<CursorShape> cursor;
    auto result = Game::loop(*game, options, [&](float dt) -> Status {
        auto window = game->windows().main();
        auto* main = window ? &*window : nullptr;
        ui.begin(main, 600, 360);
        ui.fill({0, 0, ui.width, ui.height}, Palette::background);
        if (generating.valid() || building.valid()) {
            ui.textWithFont({12, ui.height / 2 - 48, ui.width - 24, 40}, projectName, Palette::heading, "", 23, true);
            ui.text({12, ui.height / 2, ui.width - 24, 32}, generating.valid() ?
                        "Creating a project from the editor SDK..." : "Preparing assets and building the game module...",
                    Palette::secondary, true);
            if (generating.valid()) {
                if (generating.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
                    if (auto s = generating.get(); !s)
                        picker.failed(s.error());
                    else {
                        picker.created(pending);
                        building = std::async(std::launch::async, std::cref(prepare), pending);
                    }
                }
            } else if (building.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
                opened = building.get();
                if (opened)
                    game->requestQuit();
                else
                    picker.failed(newProject ? "Project saved. Build failed. Check output and reopen." :
                                               "Cannot build the game module. Check the build output.");
            }
        } else if (main && main->isKeyPressed(Key::Escape)) {
            if (picker.creating()) picker.cancel();
            else game->requestQuit();
        } else {
            auto path = picker.frame(ui, main);
            if (!path) return fail(path.error());
            if (!path->empty()) {
                pending = std::move(*path);
                projectName = ProjectBrowser::display(pending.filename());
                newProject = picker.creating();
                if (newProject) {
                    generating = std::async(std::launch::async, [pending, layout = picker.layout()]() -> Status {
                        auto sdk = ProjectBuild::localSdk();
                        if (!sdk) return fail(sdk.error());
                        return ProjectCreation::create(pending, layout, *sdk);
                    });
                } else
                    building = std::async(std::launch::async, std::cref(prepare), pending);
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
    if (generating.valid()) generating.wait();
    if (building.valid()) building.wait();
    auto stopped = game->shutdown();
    if (!result) return fail(result.error());
    if (!stopped) return fail(stopped.error());
    return opened;
}
} // namespace Editor
