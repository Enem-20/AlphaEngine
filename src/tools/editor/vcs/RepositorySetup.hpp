#pragma once
#include "RepositorySettings.hpp"
#include "OfflineEdits.hpp"
#include "TextInput.hpp"
#include "PerforcePicker.hpp"
#include <array>
#include <atomic>
#include <memory>
#include <thread>

namespace Editor::Vcs {
inline std::optional<Provider> providerTabs(Surface& ui, Provider current, Box git, Box perforce, bool enabled) {
    const bool selectGit = ui.button(git, "Git", current == Provider::Git, enabled);
    const bool selectP4 = ui.button(perforce, "Perforce", current == Provider::Perforce, enabled);
    if (selectGit && current != Provider::Git) return Provider::Git;
    if (selectP4 && current != Provider::Perforce) return Provider::Perforce;
    return {};
}

class RepositorySetup {
    using Path = std::filesystem::path;
    enum class Task { Load, Git, Test, Save, Create };
    enum Field { Origin, Port, User, Client, View, None };
    struct Response {
        Result<GitSettings> git;
        Result<ProjectConfig> p4;
        Status status;
    };
    struct Form {
        Path root;
        Result<GitSettings> git;
        Result<ProjectConfig> p4;
        bool perforce{}, failed{};
        std::string message;
        std::array<CodeDocument, None> fields;
        std::array<int, None> offsets{};
        PerforcePicker picker;
        Box anchor{};
        Field focus{None};
        std::optional<Task> confirm;
        WorkspaceSettings workspace() const {
            return {{fields[Port].text, fields[User].text, fields[Client].text}, fields[View].text};
        }
        void notify(std::string message, bool error = false) {
            this->message = std::move(message);
            failed = error;
        }
        void load(Response result) {
            git = std::move(result.git);
            p4 = std::move(result.p4);
            if (git) fields[Origin].text = git->origin;
            if (p4) {
                auto initial = p4->config;
                auto fallback = [](std::string& field, const char* name, auto validate) {
                    const char* value = std::getenv(name);
                    if (field.empty() && value && validate(value)) field = value;
                };
                fallback(initial.port, "P4PORT", PerforceConfig::endpoint);
                fallback(initial.user, "P4USER", PerforceConfig::identifier);
                fallback(initial.client, "P4CLIENT", PerforceConfig::identifier);
                fields[Port].text = initial.port;
                fields[User].text = initial.user;
                fields[Client].text = initial.client;
                fields[View].text = WorkspaceSettings{}.depot;
            }
        }
        void suggest(bool typing) {
            if (!perforce || focus < User || focus >= None) return;
            std::string_view input;
            if (typing) {
                input = fields[focus].text;
                if (focus == View) {
                    auto prefix = DepotView::prefixAt(input, fields[View].cursor);
                    if (!prefix) return picker.close();
                    input = *prefix;
                }
            }
            const auto kind = focus == User ? DirectoryKind::Users :
                              focus == Client ? DirectoryKind::Workspaces : DirectoryKind::Depots;
            picker.show(DirectoryQuery::make(kind, workspace().config, p4->config, input), typing);
        }
        void selectDepotName() {
            auto& field = fields[View];
            const DepotView view(field.text);
            const auto end = field.text.size() - view.suffix.size();
            field.move(end - view.name.size());
            field.move(end, true);
        }
        void edit(const std::vector<TextInput::Input>& events, Window* window) {
            for (const auto& event : events) {
                if (event.key.scancode == Key::Tab) {
                    picker.close();
                    focus = !perforce ? Origin : focus == None || focus == View ? Port : Field(focus + 1);
                    auto& field = fields[focus];
                    if (focus == View) {
                        selectDepotName();
                        suggest(false);
                    } else field.move(field.text.size());
                    continue;
                }
                if (focus == None) continue;
                if (picker.key(event.key.scancode, fields[focus])) continue;
                if (event.key.scancode == Key::Down) {
                    suggest(false);
                    continue;
                }
                const auto before = fields[focus].text;
                notify({});
                if (!event.text.empty())
                    TextInput::insert(fields[focus], event.text, true);
                else if (auto s = TextInput::edit(fields[focus], event.key, window, true); !s)
                    notify(s.error(), true);
                if (fields[focus].text != before) suggest(true);
            }
        }
        void field(Surface& ui, int x, int y, Field id, std::string_view label, std::string_view hint) {
            const Box area{x + 156, y, 590, 28};
            ui.text({x, y, 150, 28}, label, Palette::muted);
            if (confirm) {
                ui.fill(area, Palette::field);
                TextInput::value(ui, area, fields[id].text);
            } else {
                auto input = area;
                const bool firstViewClick = id == View && focus != View && ui.click(area);
                if (id >= User) {
                    const bool opened = picker.active() && focus == id;
                    if (ui.button({area.x + area.w - 28, y, 28, 28}, opened ? "^" : "v", opened)) {
                        focus = id;
                        if (opened) picker.close();
                        else suggest(false);
                    }
                    input.w -= 31;
                }
                if (ui.click(input)) {
                    focus = id;
                    if (id == View) suggest(false);
                    else picker.close();
                }
                if (focus == id) anchor = area;
                TextInput::field(ui, input, fields[id], offsets[id], focus == id, hint);
                if (firstViewClick && fields[id].text == WorkspaceSettings{}.depot) selectDepotName();
            }
        }
    };

    std::unique_ptr<Form> form_;
    Task task_{};
    Response response_;
    std::atomic<bool> done_{};
    std::jthread worker_;

    void start(Task task) {
        auto& form = *form_;
        form.confirm.reset();
        form.focus = None;
        form.notify({});
        task_ = task;
        done_ = false;
        worker_ = std::jthread([this, task, root = form.root, git = form.git, p4 = form.p4,
                                origin = form.fields[Origin].text, workspace = form.workspace()](std::stop_token stop) {
            Response result;
            cli::Commands commands{root, stop};
            if (task == Task::Load) {
                result.git = GitSettings::read(commands);
                result.p4 = ProjectConfig::read(root);
            } else if (task == Task::Git)
                result.status = git->apply(commands, origin);
            else
                result.status = workspace.apply(commands, *p4, task != Task::Test, task == Task::Create);
            if (result.status && task != Task::Load && task != Task::Test) {
                if (task == Task::Git) {
                    if (OfflineEdits::bound(root)) result.status = OfflineEdits::set(root, false);
                    if (result.status) OfflineEdits::release();
                } else if (!OfflineEdits::set(root, true)) {
                    OfflineEdits::protectUnavailable(root);
                    result.status =
                        Alpha::Engine::fail("Workspace saved. Check user cache permissions and reopen Setup");
                }
            }
            response_ = std::move(result);
            done_.store(true, std::memory_order_release);
        });
    }
    void request(Task task) {
        auto& form = *form_;
        form.picker.close();
        if (task == Task::Git) {
            const auto& url = form.fields[Origin].text;
            if ((!url.empty() || form.git->initialized) && !GitSettings::address(url))
                return form.notify("Use a Git URL without embedded credentials, or an absolute path.", true);
        } else {
            auto ws = form.workspace();
            if (auto s = ws.config.validate(); !s) return form.notify(s.error(), true);
            if (task == Task::Create && !ws.mapping())
                return form.notify("Enter a depot mapping such as //depot/game/...", true);
            if (task == Task::Test) return start(task);
        }
        form.focus = None;
        form.confirm = task;
        form.notify({});
    }

  public:
    bool active() const { return bool(form_); }
    bool writing() const { return worker_.joinable() && task_ != Task::Load && task_ != Task::Test; }
    bool typing() const { return active() && form_->focus != None; }
    void open(const Path& root, Provider provider) {
        if (active()) return;
        form_ = std::make_unique<Form>();
        form_->root = root;
        form_->perforce = provider == Provider::Perforce;
        start(Task::Load);
    }
    std::optional<Provider> draw(Surface& ui, const std::vector<TextInput::Input>& events, Window* window) {
        if (!active()) return {};
        auto& form = *form_;
        if (worker_.joinable() && done_.load(std::memory_order_acquire)) {
            const bool cancelled = worker_.get_stop_token().stop_requested();
            worker_.join();
            if (cancelled) {
                form_.reset();
                return {};
            }
            if (task_ == Task::Load)
                form.load(std::move(response_));
            else if (!response_.status)
                form.notify(response_.status.error(), true);
            else if (task_ == Task::Test)
                form.notify("Connected. This workspace maps the project.");
            else {
                form_.reset();
                return task_ == Task::Git ? Provider::Git : Provider::Perforce;
            }
        }
        const int x = (ui.width - 746) / 2, y = (ui.height - 368) / 2;
        ui.fill({0, 0, ui.width, ui.height}, Palette::inset);
        ui.fill({x - 20, y - 16, 786, 400}, Palette::panel);
        ui.text({x, y, 440, 28}, "Version Control  /  Setup", Palette::heading);
        ui.text({x, y + 32, 746, 24}, cli::utf8(form.root), Palette::muted);
        bool escape = window && window->isKeyPressed(Key::Escape);
        if (worker_.joinable()) {
            ui.text({x, y + 154, 746, 30},
                    task_ == Task::Load   ? "Reading project settings..."
                    : task_ == Task::Test ? "Checking workspace..."
                                          : "Saving settings...",
                    Palette::text, true);
            if ((task_ == Task::Load || task_ == Task::Test) &&
                (escape || ui.button({x + 320, y + 198, 106, 28}, "Cancel")))
                worker_.request_stop();
            return {};
        }
        if (escape && form.picker.active()) {
            form.picker.close();
            escape = false;
        }
        if (!form.confirm && (escape || ui.button({x + 664, y, 82, 27}, "Close"))) {
            form_.reset();
            return {};
        }
        if (auto next = providerTabs(ui, form.perforce ? Provider::Perforce : Provider::Git,
                                     {x, y + 67, 106, 28}, {x + 111, y + 67, 112, 28}, !form.confirm)) {
            form.picker.close();
            form.perforce = *next == Provider::Perforce;
            form.focus = None;
            form.notify({});
        }
        if ((form.perforce && !form.p4) || (!form.perforce && !form.git)) {
            ui.text({x, y + 126, 746, 28}, form.perforce ? form.p4.error() : form.git.error(), Palette::error);
            return {};
        }
        if (!form.confirm) form.edit(events, window);
        const auto pointer = ui.mouse;
        const bool overList = form.picker.captures(ui);
        if (overList) ui.mouse.inside = false;
        else if (ui.mouse.pressed && !ui.hover(form.anchor)) form.picker.close();
        if (form.perforce) {
            ui.text({x + 239, y + 67, 500, 28}, "Project settings   " + cli::utf8(form.p4->file.filename()),
                    Palette::muted);
            form.field(ui, x, y + 108, Port, "Server", "ssl:host:1666");
            form.field(ui, x, y + 144, User, "User", "P4USER");
            form.field(ui, x, y + 180, Client, "Workspace", "P4CLIENT");
            form.field(ui, x, y + 216, View, "Depot / new view", "//depot/project/...");
            ui.text({x, y + 253, 746, 24}, "Sign in with p4 login in Terminal. Setup never syncs or submits files.",
                    Palette::muted);
        } else {
            ui.text({x, y + 112, 746, 27},
                    form.git->initialized ? "Local Git repository" : "Create a local Git repository");
            form.field(ui, x, y + 150, Origin, "Remote origin",
                       form.git->initialized ? "HTTPS, SSH or absolute path" : "Optional HTTPS, SSH or absolute path");
            ui.text({x, y + 193, 746, 24}, "Keep passwords and tokens out of URLs. Use Git's credential manager.",
                    Palette::muted);
            ui.text({x, y + 221, 746, 24}, "No files will be staged, committed or pushed.", Palette::muted);
            if (OfflineEdits::bound(form.root))
                ui.text({x, y + 249, 746, 24}, "Saving Git settings will turn off Perforce checkout protection.",
                        Palette::warning);
        }
        if (form.confirm) {
            const auto action = *form.confirm;
            std::string_view text =
                action == Task::Git      ? (form.git->initialized ? "Save this origin in local Git settings?"
                                                                  : "Initialize Git in this project folder?")
                : action == Task::Create ? "Create this workspace on the server and save local settings?"
                                         : "Verify this workspace and save local settings?";
            ui.text({x, y + 286, 746, 28}, text, Palette::warning);
            if (escape || ui.button({x + 494, y + 330, 100, 30}, "Back"))
                form.confirm.reset();
            else if (ui.button({x + 600, y + 330, 146, 30}, "Confirm", true))
                start(action);
        } else {
            ui.text({x, y + 286, 746, 28}, form.message, form.failed ? Palette::error : Palette::heading);
            if (form.perforce) {
                if (ui.button({x, y + 330, 158, 30}, "Test workspace"))
                    request(Task::Test);
                else if (ui.button({x + 418, y + 330, 158, 30}, "Create workspace"))
                    request(Task::Create);
                else if (ui.button({x + 582, y + 330, 164, 30}, "Save existing", true))
                    request(Task::Save);
            } else if (ui.button({x + 582, y + 330, 164, 30}, form.git->initialized ? "Save origin" : "Initialize Git",
                                 true, !form.git->initialized || form.git->origin != form.fields[Origin].text))
                request(Task::Git);
        }
        ui.mouse = pointer;
        if (form.picker.active()) {
            if (!overList) ui.mouse.pressed = false;
            form.picker.draw(ui, form.root, form.anchor, form.fields[form.focus]);
            ui.mouse = pointer;
        }
        return {};
    }
};
} // namespace Editor::Vcs
