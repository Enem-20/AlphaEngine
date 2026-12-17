import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile


cmake, engine, tools, compiler, has_ui, simd, reflection = sys.argv[1:]
env = dict(os.environ, CXX=compiler, CMAKE_BUILD_PARALLEL_LEVEL="3", SDL_AUDIO_DRIVER="dummy")
env.pop("ALPHA_SHADER_TOOLS_DIR", None)


def run(*args, cwd=None):
    subprocess.run(args, cwd=cwd, env=env, check=True)


with tempfile.TemporaryDirectory(prefix="game-", dir=Path.cwd()) as temp:
    root = Path(temp)
    sdk = root / "sdk"
    source = root / "TestGame"
    run(cmake, "--install", engine, "--prefix", sdk)
    generate = [cmake, f"-DALPHA_PROJECT_DIR={source}", f"-DALPHA_SHADER_TOOLS_DIR={tools}",
                "-P", sdk / "lib/cmake/AlphaEngine/scripts/CreateProject.cmake"]
    run(*generate)
    main = source / "src/main.cpp"
    main.write_text(main.read_text() + "\n// local edit\n")
    retry = subprocess.run(generate, env=env, capture_output=True)
    assert retry.returncode and b"already exists" in retry.stderr and "local edit" in main.read_text()

    sdk.rename(root / "old sdk")
    game = source.rename(root / "Moved game")
    editor = {p.stem: json.loads(p.read_text()) for p in (game / ".vscode").glob("*.json")}
    assert "shader-slang.slang-language-extension" in editor["extensions"]["recommendations"]
    snippets = json.loads((game / ".vscode/AlphaEngine.code-snippets").read_text())
    assert '#include "AlphaEngine.slangh"' in snippets["AlphaEngine material"]["body"]
    slangd = game / "external/preloaded/shader-tools/bin" / ("slangd.exe" if os.name == "nt" else "slangd")
    if slangd.is_file():
        run(sys.executable, "-B", Path(__file__).with_name("slang_lsp.py"), slangd, game,
            game / "assets/shaders/fxaa.slang")
    launch = editor["launch"]["configurations"][0]
    tasks = {task["label"]: task for task in editor["tasks"]["tasks"]}
    run(cmake, *tasks[launch["preLaunchTask"]]["args"], cwd=game)
    program = launch["windows"]["program"] if os.name == "nt" else launch["program"]
    exe = Path(program.replace("${workspaceFolder}", str(game)))
    assert (game / "build/lua/AlphaEngine.lua").is_file()
    commands = (game / "build/compile_commands.json").read_text()
    assert sdk.as_posix() not in commands
    game_commands = [item["command"] for item in json.loads(commands) if game in Path(item["file"]).parents]
    assert game_commands
    for command in game_commands:
        assert ("ALPHA_DISABLE_SIMD=1" in command) == (simd == "0"), command
        if simd == "0":
            assert any(flag in command for flag in ("-fno-tree-vectorize", "-fno-vectorize", "/Qvec-")), command
    run(exe, "--headless", "--frames", "3", cwd=launch["cwd"].replace("${workspaceFolder}", str(game)))
    if has_ui == "1":
        assert "--ui" in editor["launch"]["configurations"][1]["args"]
        assert (game / "src/OceanMenu.hpp").is_file()
        assert (exe.parent / "assets/ui/FiraSans.fnt").is_file()
        assert (exe.parent / "assets/ui/FiraSans.png").is_file()
        assert (exe.parent / "assets/ui/ocean.json").is_file()
        assert (game / ".vscode/alpha-ui.schema.json").is_file()
        assert (exe.parent / "assets/hud.lua").is_file()
        run(exe, "--ui", "--headless", "--frames", "24", "--workers", "3", cwd=exe.parent)

    def timestamps():
        return {p.relative_to(exe.parent): p.stat().st_mtime_ns for p in exe.parent.rglob("*") if p.is_file()}

    before = timestamps()
    shader = game / "assets/shaders/waves.slang"
    shader.write_text("float4 shade(float2 uv, float4 tint) { return tint * 0.5; }\n")
    run(cmake, "--build", "--preset", "assets", cwd=game)
    after = timestamps()
    assert before.keys() == after.keys()
    assert [name for name in after if after[name] != before[name]] == [Path("assets/shaders/waves.ashader")]
    run(cmake, "--build", "--preset", "scripts", cwd=game)

    loader = game / "src/loaders/Palette.cpp"
    loader.parent.mkdir(exist_ok=True)
    fixture = Path(__file__).with_name("asset_api") / loader.name
    loader.write_text(fixture.read_text().replace("PALETTE_VERSION", "1"))
    (game / "assets/demo.palette").write_text("gold")
    script = game / "src/scripts/lua/move.lua"
    original = script.read_text()
    script.write_text('assert(assert(Resources.load("demo.palette")).type == "Palette")\n' + original)
    run(cmake, "--build", "--preset", "debug", cwd=game)
    run(exe, "--headless", "--frames", "3", cwd=exe.parent)
    library, = (exe.parent / "modules").glob("TestGameLoader_Palette.*")
    loader.unlink()
    script.write_text(original)
    run(cmake, "--build", "--preset", "debug", cwd=game)
    assert not library.exists()
    run(exe, "--headless", "--frames", "3", cwd=exe.parent)

    (game / "src/main.cpp").write_text("""
#include <Alpha/Engine/GameLoop.hpp>
using namespace Alpha::Engine;

Status start(Runtime& game) {
    auto hero = game.createObject("Hero");
    if (!hero) return fail(hero.error());
    return {};
}

int main(int argc, char** argv) {
    return Game::run(argc, argv, start);
}
""")
    run(cmake, "--build", "--preset", "debug", cwd=game)
    run(exe, "--headless", "--frames", "3", cwd=exe.parent)

    if reflection == "1":
        fixtures = Path(__file__).with_name("lua_components")
        for path in (fixtures / "components").glob("*.lua"):
            (game / "src/components" / path.name).write_bytes(path.read_bytes())
        (game / "src/scripts/lua/Controller.lua").write_bytes((fixtures / "Controller.lua").read_bytes())
        (game / "src/main.cpp").write_text("""
#include <Alpha/Engine/GameLoop.hpp>
#include <components/Health.hpp>
using namespace Alpha::Engine;

int main(int argc, char** argv) {
    return Game::launch(argc, argv, "TestGame", [](Runtime& game, const Game::Launch&) -> Status {
        auto hero = game.createObject("Hero");
        if (!hero) return fail(hero.error());
        auto controller = (*hero)->addBehaviour("Lua", "Controller.lua");
        if (!controller) return fail(controller.error());
        if (auto result = game.tick(.01f); !result) return result;
        auto* hp = (*hero)->getComponent<Health>();
        if (!hp || hp->current != 76) return fail("Lua component was not bound");
        return {};
    });
}
""")
        assert not list((game / "external/preloaded/implibs/AlphaEngine").rglob("*.py"))
        run(cmake, "--preset", "debug", "-DCMAKE_DISABLE_FIND_PACKAGE_Python3=ON", cwd=game)
        run(cmake, "--build", "--preset", "debug", "--clean-first", cwd=game)
        run(exe, "--headless", "--frames", "1", cwd=exe.parent)
        hints = (game / "build/lua/AlphaEngine.lua").read_text()
        assert "Alpha.Components.Health.Key" in hints and "function object:damage(amount)" in hints
        run(cmake, "--install", "build", cwd=game)
        installed = game / "build/dist/debug/bin" / exe.name
        run(installed, "--headless", "--frames", "1", cwd=installed.parent)
