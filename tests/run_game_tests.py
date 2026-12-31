"""Run the opt-in check_game_data target on disposable MWM installations."""
from contextlib import redirect_stdout
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "scripts"))
import bake_slrr_fonts
import prepare_game
from test_bake_slrr_fonts import write_otf_fixture


def mirror(source, target, *, patch=False):
    # Use the installer's exclusions and validation. Keep the original spelling
    # but leave read-only directory and file permissions behind.
    entries = prepare_game.inventory(source, patch=patch)
    target.mkdir()
    for path in entries.values():
        out = target / path.relative_to(source)
        if path.is_dir():
            out.mkdir()
        else:
            shutil.copyfile(path, out)


def stage(stock, work):
    data = work / "data"
    game = data / "game"
    patch = REPO / "patch"
    # The setup tool's launch hint would point at a short-lived test folder.
    with redirect_stdout(None):
        prepare_game.prepare(stock, patch, game)
    # Swaybar comparisons also need unpatched bytecode and the patch overlay.
    # Never give an executable a path to the original installation.
    mirror(stock, work / "stock")
    mirror(patch, data / "patch", patch=True)
    bake_slrr_fonts.bake_all(game)
    write_otf_fixture(data / "build" / "font-fixtures" / "test.otf")


def run(programs, work):
    data = work / "data"
    env = dict(os.environ, SLRR_GAME_ROOT=str(data / "game"),
               SLRR_STOCK_GAME_ROOT=str(work / "stock"), SLRR_NO_DIALOGS="1",
               SDL_AUDIO_DRIVER="dummy")
    failed = []
    for program in programs:
        name = program.stem.removesuffix("_test")
        print(f"Running {name}", flush=True)
        # port_flow opens data/game. The other tests open game or use the environment.
        cwd = work if name == "port_flow" else data
        result = subprocess.run([program], cwd=cwd, env=env, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, text=True, errors="replace")
        if result.returncode:
            print(result.stdout, end="")
            print(f"{name} exited with {result.returncode}")
            failed.append(name)
        else:
            for line in result.stdout.splitlines():
                if "SKIP" in line:
                    print(line)
    if failed:
        raise ValueError("Failed game tests: " + ", ".join(failed))
    print(f"Passed all {len(programs)} game test programs")


def main(programs):
    source = os.environ.get("SLRR_STOCK_GAME_ROOT")
    if not source or not Path(source).is_absolute():
        raise ValueError("Set SLRR_STOCK_GAME_ROOT to the absolute path of an unpatched 2.2.1 MWM game")
    stock = Path(source).resolve()
    build = Path.cwd()
    if build == stock or stock in build.parents:
        raise ValueError("Use a build directory outside the original game")
    if not programs or not all(p.is_file() for p in programs):
        raise ValueError("Build and run the check_game_data target")
    bake_slrr_fonts.dependencies()
    with tempfile.TemporaryDirectory(prefix="mwm-", dir=build) as folder:
        print("Preparing temporary installations and font fixtures", flush=True)
        work = Path(folder)
        stage(stock, work)
        run(programs, work)


if __name__ == "__main__":
    sys.stdout.reconfigure(errors="backslashreplace")
    try:
        main([Path(arg).resolve() for arg in sys.argv[1:]])
    except (OSError, ValueError) as exc:
        sys.exit(f"Game tests failed: {exc}")
