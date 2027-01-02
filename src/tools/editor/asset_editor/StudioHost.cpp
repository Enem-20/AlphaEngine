#include "StudioHost.hpp"
#include "AnimationStudio.hpp"
#include "AudioStudio.hpp"
#include "BehaviorStudio.hpp"
#include "BehaviorPause.hpp"
#include "DialogueStudio.hpp"
#include "EffectStudio.hpp"
#include "InputActionsStudio.hpp"
#include "DataStudio.hpp"
#include "ShaderStudio.hpp"
#include "WorldStudio.hpp"
#include "TerrainStudio.hpp"
#include "vcs/AccessHint.hpp"
#include "vcs/VersionStudio.hpp"
#include <variant>

namespace Editor {
namespace {
struct StudioType {
    std::string_view suffix, key;
};
constexpr StudioType types[]{{".anim.json", "AnimationStudio"},
                             {".mixer.json", "AudioStudio"},
                             {".inputs.json", "InputActionsStudio"},
                             {".table.json", "DataStudio"},
                             {".sequence.json", "DataStudio"},
                             {".fx.json", "EffectStudio"},
                             {".ecs.json", "BehaviorStudio"},
                             {".world.json", "WorldStudio"},
                             {".terrain.json", "TerrainStudio"},
                             {".shadergraph.json", "ShaderStudio"}};
} // namespace

struct StudioHost::Active {
    std::variant<AnimationStudio, EffectStudio, BehaviorStudio, ShaderStudio, WorldStudio, TerrainStudio,
                 AudioStudio, InputActionsStudio, DataStudio, DialogueStudio, Vcs::VersionStudio> studio;
    bool confirmDiscard{};
};
StudioHost::StudioHost() = default;
StudioHost::~StudioHost() = default;
std::string_view StudioHost::command(const std::filesystem::path& file) {
    const auto name = file.filename().generic_string();
    for (const auto& t : types)
        if (name.ends_with(t.suffix)) return t.key;
    return {};
}
bool StudioHost::handles(std::string_view key) {
    return key == "VersionStudio" || key == "DialogueStudio" ||
           std::ranges::any_of(types, [&](auto& t) { return key == t.key; });
}
Status StudioHost::open(std::string_view key, const std::filesystem::path& path,
                        std::span<const ComponentSource> sources,
                        std::function<bool(const std::filesystem::path&)> modified,
                        std::shared_ptr<const PlayApi> module, Document* document, Vcs::FileIntent intent) {
    if (active()) return fail("Finish the open tool first");
    auto next = std::make_unique<Active>();
    files_.modified = std::move(modified);
    if (!path.empty() && key != "VersionStudio")
        if (auto s = files_.check(path); !s) return s;
    Status result;
    if (key == "VersionStudio") {
        result = next->studio.emplace<Vcs::VersionStudio>().open(project.root, path, files_, std::move(intent));
    } else if (key == "DialogueStudio") {
        result = next->studio.emplace<DialogueStudio>().open(path, files_);
    } else if (key == "AnimationStudio") {
        auto& animation = std::get<AnimationStudio>(next->studio);
        animation.files(&files_);
        if (path.empty())
            animation.open();
        else
            result = animation.open(path);
    } else if (key == "AudioStudio")
        result = next->studio.emplace<AudioStudio>().open(project.root, path, &files_);
    else if (key == "InputActionsStudio")
        result = next->studio.emplace<InputActionsStudio>().open(project.root, path, files_);
    else if (key == "DataStudio")
        result = next->studio.emplace<DataStudio>().open(project.root, path, files_);
    else if (key == "EffectStudio")
        result = next->studio.emplace<EffectStudio>().open(project.root, path, &files_);
    else if (key == "BehaviorStudio") {
        auto& behavior = next->studio.emplace<BehaviorStudio>();
        if (module && module->graphTrace)
            behavior.trace({module, &module->graphTrace()}, Behavior::attachPauseWindow);
        result = behavior.open(project.root, path, sources, &files_);
    } else if (key == "TerrainStudio") {
        if (!document) return fail("Choose a scene first");
        result = next->studio.emplace<TerrainStudio>().open(project.root, path, *document, &files_);
    } else if (key == "WorldStudio") {
        if (!document) return fail("Choose a scene first");
        result = next->studio.emplace<WorldStudio>().open(project.root, path, *document, &files_);
    } else if (key == "ShaderStudio") {
        auto& shader = next->studio.emplace<ShaderStudio>();
        shader.files(&files_);
        result = shader.open(path);
    } else
        return fail("Unknown project tool");
    if (result) {
        files_.blocked.clear();
        files_.localWrites.clear();
        checkout_.clear();
        state_ = std::move(next);
    }
    return result;
}
bool StudioHost::dirty() const {
    return active() && std::visit([](const auto& tool) {
        if constexpr (requires { tool.dirty(); }) return tool.dirty();
        else return false;
    }, state_->studio);
}
std::filesystem::path StudioHost::editPath() const {
    if (!state_) return {};
    return std::visit([](const auto& tool) -> std::filesystem::path {
        if constexpr (requires { tool.editPath(); }) return tool.editPath();
        else return {};
    }, state_->studio);
}
void StudioHost::poll() {
    if (auto* vcs = active() ? std::get_if<Vcs::VersionStudio>(&state_->studio) : nullptr) vcs->poll();
}
bool StudioHost::writing() const {
    auto* vcs = active() ? std::get_if<Vcs::VersionStudio>(&state_->studio) : nullptr;
    return vcs && vcs->writing();
}
Status StudioHost::review(const std::filesystem::path& path, Vcs::FileIntent intent) {
    auto* vcs = active() ? std::get_if<Vcs::VersionStudio>(&state_->studio) : nullptr;
    if (!vcs || !vcs->canRetarget()) return fail("Finish the current Version Control operation first");
    return vcs->open(project.root, path, files_, std::move(intent));
}
bool StudioHost::typing() const {
    return active() && std::visit(
                           [](const auto& studio) {
                               if constexpr (requires { studio.typing(); })
                                   return studio.typing();
                               else
                                   return false;
                           },
                           state_->studio);
}
void StudioHost::draw(Surface& ui, const std::vector<TextInput::Input>& events, Window* window, float dt,
                      GameFrame& frame, Runtime* runtime) {
    const bool keep = std::visit(
        [&](auto& tool) {
            auto render = [&](const std::vector<TextInput::Input>& input, Window* keys) {
                if constexpr (requires { tool.draw(ui, input, keys, dt, frame, runtime); })
                    tool.draw(ui, input, keys, dt, frame, runtime);
                else if constexpr (requires { tool.draw(ui, input, keys, dt, frame); })
                    tool.draw(ui, input, keys, dt, frame);
                else if constexpr (requires { tool.draw(ui, input, keys, dt); })
                    tool.draw(ui, input, keys, dt);
                else if constexpr (requires { tool.draw(ui, keys, dt); })
                    tool.draw(ui, keys, dt);
                else
                    tool.draw(ui, keys);
            };
            // The dialogue graph and its text inspector both support read-only navigation.
            std::filesystem::path draft;
            if constexpr (requires { tool.editPath(); } && !std::is_same_v<std::decay_t<decltype(tool)>, DialogueStudio>) {
                // The current document can change inside a studio, e.g. when opening a shader
                // from a material. Always check the resolved source, never the launch argument.
                const auto& path = tool.editPath();
                const auto access = files_.storage().access(path);
                if (access.localSave) draft = path;
                const bool readOnly = !Vcs::AccessHint::writable(access);
                if (readOnly || state_->confirmDiscard) {
                    const auto pointer = ui.mouse;
                    const auto gestures = ui.gestures;
                    ui.mouse.pressed = ui.mouse.down = ui.mouse.released = false;
                    ui.gestures.pressed &= MiddleButton;
                    ui.gestures.held &= MiddleButton | RightButton;
                    ui.gestures.twice = ui.gestures.thrice = false;
                    if constexpr (requires { tool.cancelDrag(); }) tool.cancelDrag();
                    render({}, nullptr);
                    ui.mouse = pointer;
                    ui.gestures = gestures;
                    ui.fill({0,0,ui.width,35},Palette::panel);
                    const bool escape = window && window->isKeyPressed(Key::Escape);
                    if (state_->confirmDiscard) {
                        ui.text({10,5,ui.width-225,25},"Discard unsaved changes?",Palette::warning);
                        if (ui.button({ui.width-209,5,98,25},"Discard")) return false;
                        if (escape || ui.button({ui.width-106,5,96,25},"Cancel")) state_->confirmDiscard = false;
                        return true;
                    }
                    int start = ui.width-202;
                    if constexpr (requires { tool.previewControls(ui,0); }) {
                        start -= 182;
                        if (start > 140) tool.previewControls(ui,start);
                    }
                    Vcs::AccessHint::icon(ui, {8, 5, 18, 25}, access);
                    ui.text({30,5,start-36,25},std::string(Vcs::AccessHint::title(access)) + "    " +
                            path.filename().string(),Palette::warning);
                    if (ui.button({ui.width-196,5,106,25}, Vcs::AccessHint::checkoutLabel(access),
                                  false, Vcs::AccessHint::canCheckout(access))) checkout_ = path;
                    if (escape || ui.button({ui.width-85,5,77,25},"Close")) {
                        if (!tool.dirty() && !typing()) return false;
                        state_->confirmDiscard = true;
                    }
                    if (ui.hover({0, 0, start, 35})) Vcs::AccessHint::tooltip(ui, access);
                    return true;
                }
            }
            if (!files_.blocked.empty() && files_.storage().editable(files_.blocked)) files_.blocked.clear();
            if constexpr (std::is_same_v<std::decay_t<decltype(tool)>, DialogueStudio>) {
                // The graph already shows the checkout status of its primary locale.
                const auto access = files_.storage().access(tool.editPath());
                if (!access.localSave)
                    draft = files_.nextDraft();
            } else if constexpr (requires { tool.editPath(); }) {
                if (draft.empty()) draft = files_.nextDraft();
            }
            // A generated companion can still be waiting for its own checkout.
            Box notice{0,ui.height-34,ui.width,34};
            const bool show = !files_.blocked.empty() || !draft.empty();
            const auto pointer = ui.mouse;
            if (show && ui.hover(notice)) ui.mouse = {};
            if (show) ui.height -= notice.h;
            render(events, window);
            if (show) ui.height += notice.h;
            ui.mouse = pointer;
            if constexpr (requires { tool.takeCheckout(); }) checkout_ = tool.takeCheckout();
            if (!files_.blocked.empty()) {
                ui.fill(notice,Palette::panel);
                const auto access = files_.storage().access(files_.blocked);
                Vcs::AccessHint::icon(ui, {8, notice.y+4, 18, 26}, access);
                ui.text({30,notice.y+4,ui.width-225,26},"Required for save    " +
                        files_.blocked.lexically_relative(project.root).generic_string(),Palette::warning);
                if (ui.button({ui.width-188,notice.y+4,106,26}, Vcs::AccessHint::checkoutLabel(access),
                              false, show && Vcs::AccessHint::canCheckout(access))) checkout_ = files_.blocked;
                if (ui.button({ui.width-76,notice.y+4,68,26},"Hide",false,show)) files_.blocked.clear();
                if (!files_.blocked.empty()) Vcs::AccessHint::draw(ui, files_.blocked, notice);
            } else if (!draft.empty()) {
                const auto access = files_.storage().access(draft);
                if (!access.localSave) return tool.active();
                ui.fill(notice, Palette::panel);
                const bool canCheckout = Vcs::AccessHint::canCheckout(access);
                Vcs::AccessHint::icon(ui, {8, notice.y+4, 18, 26}, access);
                ui.text({30, notice.y+4, ui.width-153, 26}, std::string(Vcs::AccessHint::saveHint(access)) +
                        "    " + draft.lexically_relative(project.root).generic_string(),
                        access.syncing || canCheckout ? Palette::heading : Palette::warning);
                if (ui.button({ui.width-114, notice.y+4, 106, 26}, Vcs::AccessHint::checkoutLabel(access),
                              false, canCheckout)) checkout_ = draft;
                Vcs::AccessHint::draw(ui, draft, notice);
            }
            return tool.active();
        },
        state_->studio);
    if (!keep) {
        state_.reset();
        checkout_.clear();
        files_.blocked.clear();
    }
}
} // namespace Editor
