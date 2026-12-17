import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


source, sdk, compiler = (Path(arg).resolve(strict=True) for arg in sys.argv[1:])
tests = Path(__file__).resolve().parent
build = tests.parent / "build"
build.mkdir(exist_ok=True)
env = dict(os.environ, ALPHA_PS1_SDK=str(sdk), ALPHA_PS1_GXX=str(compiler),
           SDL_AUDIO_DRIVER="dummy", CMAKE_BUILD_PARALLEL_LEVEL="3")
presets = ("desktop", "ps1")


def run(*command, cwd, timeout=600):
    subprocess.run(command, cwd=cwd, env=env, check=True, timeout=timeout)


def rebuild(game):
    for preset in presets:
        run("cmake", "--build", "--preset", preset, cwd=game)


def verify(game, markers):
    disc = game / "build/ps1"
    cue, = disc.glob("*.cue")
    name = cue.stem
    run("cmake", f"-DGAME={name}", "-P", tests / "ps1_image.cmake", cwd=disc)
    desktop = game / "build/desktop/bin" / (name + ".exe" if os.name == "nt" else name)
    for binary in (desktop, cue.with_suffix(".exe")):
        data = binary.read_bytes()
        for marker in markers:
            if marker.encode() not in data:
                raise RuntimeError(f"{binary} does not contain {marker}")
    archive = (desktop.parent / f"{name}.pak").read_bytes()
    if (desktop.parent / "assets/materials/glider.material.json").exists():
        raise RuntimeError("Source material deployed alongside its compiled archive")
    if not archive or len(archive) % 2048 or archive != cue.with_suffix(".pak").read_bytes():
        raise RuntimeError("Desktop and PlayStation archives differ or are not sector-aligned")
    track = cue.with_suffix(".bin").read_bytes()
    offset = track.find(archive[:2048])
    if offset < 0:
        raise RuntimeError("Game archive missing from the PlayStation disc")
    for pos in range(0, len(archive), 2048):
        if track[offset:offset + 2048] != archive[pos:pos + 2048]:
            raise RuntimeError(f"PlayStation disc differs from the game archive at byte {pos}")
        offset += 2352
    run(desktop, "--headless", "--frames", "4", cwd=desktop.parent, timeout=30)
    return archive


with tempfile.TemporaryDirectory(prefix="portable-", dir=build) as temp:
    game = Path(temp) / source.name
    shutil.copytree(source, game, ignore=shutil.ignore_patterns("build", ".git", ".cache"))
    for preset in presets:
        run("cmake", "--workflow", "--preset", preset, cwd=game)
    api = game / "external/preloaded/implibs/AlphaEngine"
    for header in ("Game.hpp", "Runtime.hpp", "GameObject.hpp", "Script.hpp", "Asset.hpp", "RuntimeResources.hpp", "Material.hpp"):
        public = Path("include/Alpha/Engine") / header
        if (api / "desktop" / public).read_bytes() != (api / "ps1" / public).read_bytes():
            raise RuntimeError(f"Different public headers for {header}")
        if any((game / "build").rglob(f"Alpha/Engine/{header}")):
            raise RuntimeError(f"Generated header shadows {header}")
    interface = (api / "desktop/include/Alpha/Engine/Runtime.hpp").read_text()
    if any(flag in interface for flag in ("ALPHA_PS1", "ALPHA_PACKED_GAME")):
        raise RuntimeError("Platform selection leaked into the Runtime API")
    archive = verify(game, ())

    material = game / "assets/materials/glider.material.json"
    source_bytes = material.read_bytes()
    edited = json.loads(source_bytes)
    edited["tint"] = "#012345" if edited.get("tint") != "#012345" else "#ffffff"
    material.write_text(json.dumps(edited), encoding="utf-8")
    rebuild(game)
    if verify(game, ()) == archive:
        raise RuntimeError("Changing a material did not rebuild the game archive")
    material.write_bytes(source_bytes)
    rebuild(game)
    if verify(game, ()) != archive:
        raise RuntimeError("Restoring the material did not restore the original game archive")

    shader = game / "assets/shaders/fxaa.slang"
    binary = game / "build/desktop/bin/assets/shaders/fxaa.ashader"
    image, = (game / "build/ps1").glob("*.exe")
    effect, original = binary.read_bytes(), image.read_bytes()
    shader.write_text('#include "AlphaEngine.slangh"\nfloat4 shade(float2 uv, float4 settings) '
                      '{ return albedo.Sample(uv) * settings; }\n', encoding="utf-8")
    rebuild(game)
    if binary.read_bytes() == effect:
        raise RuntimeError("Changing a Slang source did not rebuild the desktop shader")
    if image.read_bytes() != original or any(image.parent.rglob("*.ashader")):
        raise RuntimeError("A desktop-only shader changed the PlayStation image")
    if verify(game, ()) != archive:
        raise RuntimeError("A desktop-only shader changed the shared game archive")

    scripts = game / "src/scripts"
    lua = scripts / "lua/glide.lua"
    with lua.open("a", encoding="utf-8") as stream:
        stream.write('\nassert(self.state, "portable_lua_rebuild")\n')
    rebuild(game)
    verify(game, ("portable_lua_rebuild",))

    limits = game / "limits.json"
    settings = json.loads(limits.read_text(encoding="utf-8"))
    settings.update(objects=16, widgets=8, vertices=32, triangles=16, resources=8, objectNameBytes=24, luaInstances=1)
    settings["desktop"]["dynamic"] = False
    settings["ps1"]["drawCommands"] = 255
    settings["desktop"]["drawCommands"] = 255
    limits.write_text(json.dumps(settings), encoding="utf-8")
    cpp = scripts / "cpp/PortableProbe.cpp"
    cpp.parent.mkdir(exist_ok=True)
    cpp.write_text("""#include <Alpha/Engine/Game.hpp>
#include <algorithm>
#include <array>
#include <expected>
#include <filesystem>
#include <meta>
#include <span>
#include <optional>
#include <string_view>
namespace {
using namespace Alpha::Engine;
static_assert(!GameLimits::dynamic && GameLimits::objects == 16 && GameLimits::drawCommands == 255);
static_assert(GameLimits::objectNameBytes == 24 && GameLimits::luaInstances == 1);
static_assert(sizeof(GameFrame) >= 255 * sizeof(DrawCommand));
static_assert(sizeof(GameResources<>) >= GameLimits::resourceBytes);
static_assert(GameLua::capacity() == GameLimits::luaBytes);
static_assert(GameArchive::schema<unsigned>() != 0);
static_assert(std::is_same_v<decltype(std::declval<Runtime&>().jobs()), GameJobs&>);
class Metadata {
    int value = 19;
};
constexpr auto fields = std::define_static_array(
    std::meta::nonstatic_data_members_of(^^Metadata, std::meta::access_context::unchecked()));
static_assert(std::meta::identifier_of(fields[0]) == "value" && Metadata{}.[:fields[0]:] == 19);
consteval std::optional<int> best(std::span<int> input, std::string_view name) {
    if (input.empty() || name.empty()) return std::nullopt;
    std::ranges::sort(input);
    return input.back();
}
static_assert([] consteval {
    std::array<int, 3> values{3, 7, 2};
    Alpha::Engine::Result<int> score = *best(values, "score");
    return *score == 7 && !best({}, "score");
}());
const char* volatile marker;
struct Probe {
    Probe() noexcept {
        auto file = std::filesystem::path("materials") / "glider.amaterial";
        if (file.stem() == "glider") marker = "portable_cpp_discovery";
    }
} probe;
}
""", encoding="utf-8")
    rebuild(game)
    verify(game, ("portable_lua_rebuild", "portable_cpp_discovery"))

    before = image.read_bytes()
    shutil.copyfile(tests / "game_api/contract.cpp", game / "src/main.cpp")
    shutil.copyfile(tests / "game_api/scripts/cpp/Player.hpp", scripts / "cpp/Player.hpp")
    rebuild(game)
    verify(game, ())
    if image.read_bytes() == before:
        raise RuntimeError("The PS1 build did not pick up the new game entry point")
    bin_dir = game / "build/desktop/bin"
    if not any(bin_dir.glob("BAALPHA-R*.aslot")) or not (bin_dir / "saves/player.asav").is_file():
        raise RuntimeError("Missing saved resource or scene")
