"""Run the opt-in game checks on disposable MWM installations."""
import argparse
from contextlib import redirect_stdout
import os
from pathlib import Path
import re
import shutil
import struct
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


def stage(stock, work, *, fixtures):
    data = work / "data"
    game = data / "game"
    patch = REPO / "patch"
    # The setup tool's launch hint would point at a short-lived test folder.
    with redirect_stdout(None):
        prepare_game.prepare(stock, patch, game)
    if not fixtures:
        return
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


def check(work, label, command, *, expected=0, messages=()):
    data = work / "data"
    env = dict(os.environ, SLRR_GAME_ROOT=str(data / "game"), SLRR_NO_DIALOGS="1",
               SLRR_PIPELINE_CACHE="0", SDL_AUDIO_DRIVER="dummy")
    env.pop("SLRR_STOCK_GAME_ROOT", None)

    print(f"Running {label}", flush=True)
    # Keep stderr separate. Traffic diagnostics can split a buffered stdout line.
    try:
        # Windowed drives have no frame cap. Allow for software Vulkan, but
        # fail a stuck boot, dialog or solver even if it never reaches the bench.
        result = subprocess.run(command, cwd=data, env=env, capture_output=True,
                                text=True, errors="replace", timeout=1800)
    except subprocess.TimeoutExpired as exc:
        raise ValueError(f"{label} timed out after {exc.timeout} seconds") from exc
    missing = [m for m in messages if m not in result.stdout and m not in result.stderr]
    if result.returncode != expected or missing:
        print(result.stdout, end="")
        print(result.stderr, end="", file=sys.stderr)
        raise ValueError(f"{label} exited with {result.returncode}, expected {expected}, "
                         f"missing messages {missing}")
    return result


def scene_samples(label, output, seconds):
    pattern = (r"\[fingerprint\] t=(?P<time>\d+)\.0 cars=(?P<cars>[1-9]\d*) "
               r"hidden=(?P<hidden>\d+) impacts=(?P<impacts>\d+) hash=(?P<hash>[0-9a-f]{16})")
    lines = [line for line in output.splitlines() if line.startswith("[fingerprint] ")]
    samples = [re.fullmatch(pattern, line) for line in lines]
    if len(samples) != seconds + 1 or any(not m or int(m["time"]) != i for i, m in enumerate(samples)):
        raise ValueError(f"{label} has incomplete scene samples: {lines}")
    return samples


def run_drive(host, work):
    # The Baiern sheds two panels on impact in the reference game.
    # Compare the entire scene across processes, including the time after impact.
    drive = [host, "--game", "--root", "game", "--headless-frames", "1600", "--seed", "42",
             "--spawn-car", "cars/racers/Baiern.rpk:0x6", "--bench-map", "ValoCity",
             "--bench-drive", "10", "--bench-time", "13", "--physics-hz", "1000"]

    def sample(mode, *options):
        label = f"{mode} drive"
        out = check(work, label, [*drive, *options],
                    messages=[f"[bench] physics={mode} hz=1000", "[bench] drive done"])
        samples = scene_samples(label, out.stdout, 10)
        if int(samples[0]["impacts"]) or not int(samples[-1]["impacts"]):
            raise ValueError(f"{label} did not exercise the collision: {samples[-1][0]}")
        return [m[0] for m in samples]

    threaded = sample("threaded")
    inline = sample("inline", "--physics-inline")
    for left, right in zip(threaded, inline):
        if left != right:
            raise ValueError(f"Drive mismatch\nthreaded {left}\ninline   {right}")
    print(f"Matched all {len(threaded)} drive samples through impact")

    # Start the menu demo with default traffic and pedestrian sliders,
    # even if someone turned them off in their original installation.
    game = work / "data" / "game"
    for child in game.iterdir():
        if child.name.lower() == "save" and child.is_dir():
            child.rename(work / "copied-saves")
            break
    demo = check(work, "menu demo",
                 [host, "--game", "--root", "game", "--headless-frames", "1200", "--seed", "42",
                  "--auto-cmd", "demo", "--bench-drive", "2", "--bench-time", "13"],
                 messages=["[demo] measuring 2.0 s", "[bench] drive done"])
    samples = scene_samples("menu demo", demo.stdout, 2)
    for verb in ("obs_add", "camera"):
        if f"command '{verb}' not handled" in demo.stdout:
            raise ValueError(f"Menu demo dropped {verb}")
    if max(int(m["cars"]) - int(m["hidden"]) for m in samples) <= 2:
        raise ValueError("Menu demo has only the two racers")
    if len({m["hash"] for m in samples}) == 1:
        raise ValueError("Menu demo scene never changed")
    if not re.search(r"\[ped\] want=\d+ active=[1-9]", demo.stderr):
        raise ValueError("Menu demo has no active pedestrians")
    print("Passed menu demo with traffic and pedestrians")


def check_frame(image):
    with image.open("rb") as stream:
        header = stream.read(18)
        if len(header) != 18 or header[:3] != b"\0\0\2" or header[16] != 32:
            raise ValueError(f"Invalid 32-bit TGA header in {image.name}")
        width, height = struct.unpack_from("<HH", header, 12)
        pixels = stream.read()
    if not width or not height or len(pixels) != 4 * width * height:
        raise ValueError(f"Incomplete frame in {image.name}")
    # Ignore alpha. A clear colour alone does not establish a successful draw.
    if all(pixels[i::4].count(pixels[i]) == width * height for i in range(3)):
        raise ValueError(f"Blank frame in {image.name}")


def run_desktop(splash, mesh, host, work):
    check(work, "windowed splash and menu", [splash, "--window"])
    check(work, "installed scene meshes", [mesh])
    shots = work / "drive captures"
    drive = [host, "--game", "--root", "game", "--window", "--no-vsync", "--seed", "42",
             "--spawn-car", "cars/racers/Baiern.rpk:0x6", "--bench-map", "ValoCity",
             "--bench-drive", "1", "--bench-shot-every", "1", "--bench-shots", shots]
    done = "[bench] drive done"
    check(work, "day drive and final frame", [*drive, "--bench-time", "13"], messages=[done])
    first, last = shots / "t000.tga", shots / "t001.tga"
    for image in (first, last):
        check_frame(image)

    # Force a late write failure on the last frame, after a successful readback.
    # The parent remains writable even when running with elevated privileges.
    first.unlink()
    last.unlink()
    last.mkdir()
    check(work, "night drive with a blocked output", [*drive, "--bench-time", "23"], expected=13,
          messages=[done, "[bench] screenshot not saved", last.name])
    check_frame(first)
    if not last.is_dir():
        raise ValueError("The blocked destination was lost")
    print("Passed windowed game checks")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--desktop", action="store_true")
    mode.add_argument("--drive", action="store_true")
    parser.add_argument("programs", type=Path, nargs="+")
    args = parser.parse_args()
    programs = [p.resolve() for p in args.programs]
    source = os.environ.get("SLRR_STOCK_GAME_ROOT")
    if not source or not Path(source).is_absolute():
        raise ValueError("Set SLRR_STOCK_GAME_ROOT to the absolute path of an unpatched 2.2.1 MWM game")
    stock = Path(source).resolve()
    build = Path.cwd()
    if build == stock or stock in build.parents:
        raise ValueError("Use a build directory outside the original game")
    if ((args.desktop and len(programs) != 3) or (args.drive and len(programs) != 1)
            or not all(p.is_file() for p in programs)):
        raise ValueError("Build and run check_game_data, check_game_drive or check_game_desktop")
    fixtures = not (args.desktop or args.drive)
    if fixtures:
        bake_slrr_fonts.dependencies()
    with tempfile.TemporaryDirectory(prefix="mwm-", dir=build) as folder:
        print("Preparing temporary game data", flush=True)
        work = Path(folder)
        stage(stock, work, fixtures=fixtures)
        if args.desktop:
            run_desktop(*programs, work)
        elif args.drive:
            run_drive(programs[0], work)
        else:
            run(programs, work)


if __name__ == "__main__":
    sys.stdout.reconfigure(errors="backslashreplace")
    try:
        main()
    except (OSError, ValueError) as exc:
        sys.exit(f"Game tests failed: {exc}")
