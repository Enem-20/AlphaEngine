#include "StudioHost.hpp"
#include "AnimationStudio.hpp"
#include "AudioStudio.hpp"
#include "BehaviorStudio.hpp"
#include "EditorProject.hpp"
#include "EffectStudio.hpp"
#include "ShaderStudio.hpp"
#include "WorldStudio.hpp"
#include "TerrainStudio.hpp"
#include "vcs/VersionStudio.hpp"
#include <variant>

namespace Editor {
namespace {
struct StudioType {
    std::string_view suffix, key;
};
constexpr StudioType types[]{{".anim.json", "AnimationStudio"},
                             {".mixer.json", "AudioStudio"},
                             {".fx.json", "EffectStudio"},
                             {".ecs.json", "BehaviorStudio"},
                             {".world.json", "WorldStudio"},
                             {".terrain.json", "TerrainStudio"},
                             {".shadergraph.json", "ShaderStudio"}};
} // namespace

struct StudioHost::Active {
    std::variant<AnimationStudio, EffectStudio, BehaviorStudio, ShaderStudio, WorldStudio, TerrainStudio, AudioStudio, Vcs::VersionStudio> studio;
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
    return key == "VersionStudio" || std::ranges::any_of(types, [&](auto& t) { return key == t.key; });
}
Status StudioHost::open(std::string_view key, const std::filesystem::path& path,
                        std::span<const ComponentSource> sources,
                        std::function<bool(const std::filesystem::path&)> modified,
                        std::shared_ptr<const PlayApi> module, Document* document) {
    if (active()) return fail("Finish the open tool first");
    auto next = std::make_unique<Active>();
    files_.modified = std::move(modified);
    if (!path.empty())
        if (auto s = files_.check(path); !s) return s;
    Status result;
    if (key == "VersionStudio") {
        result = next->studio.emplace<Vcs::VersionStudio>().open(project.root, path, files_);
    } else if (key == "AnimationStudio") {
        auto& animation = std::get<AnimationStudio>(next->studio);
        animation.files(&files_);
        if (path.empty())
            animation.open();
        else
            result = animation.open(path);
    } else if (key == "AudioStudio")
        result = next->studio.emplace<AudioStudio>().open(project.root, path, &files_);
    else if (key == "EffectStudio")
        result = next->studio.emplace<EffectStudio>().open(project.root, path, &files_);
    else if (key == "BehaviorStudio") {
        auto& behavior = next->studio.emplace<BehaviorStudio>();
        if (module && module->graphTrace)
            behavior.trace({module, &module->graphTrace()});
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
        state_ = std::move(next);
    }
    return result;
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
            if constexpr (requires { tool.draw(ui, events, window, dt, frame, runtime); })
                tool.draw(ui, events, window, dt, frame, runtime);
            else if constexpr (requires { tool.draw(ui, events, window, dt, frame); })
                tool.draw(ui, events, window, dt, frame);
            else if constexpr (requires { tool.draw(ui, events, window, dt); })
                tool.draw(ui, events, window, dt);
            else if constexpr (requires { tool.draw(ui, window, dt); })
                tool.draw(ui, window, dt);
            else
                tool.draw(ui, window);
            return tool.active();
        },
        state_->studio);
    if (!keep) state_.reset();
}
} // namespace Editor
