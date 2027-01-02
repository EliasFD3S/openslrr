"""Make a separate writable game tree from a stock SLRR install and the matching patch."""
import argparse
import contextlib
import os
from pathlib import Path
import shutil
import stat
import sys
import tempfile


def inventory(root, patch=False):
    """Use one spelling per relative path, including every parent directory."""
    if not root.is_dir():
        raise ValueError(f"Missing directory {root}")
    entries = {}
    pending = [(root, ())]
    while pending:
        folder, parent = pending.pop()
        for path in folder.iterdir():
            name = path.name.lower()
            if name in {".git", ".ds_store", "thumbs.db"} or name.startswith("._"):
                continue
            info = path.lstat()
            if stat.S_ISLNK(info.st_mode) or getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT:
                raise ValueError(f"Cannot copy a link or junction safely at {path}")
            key = parent + (name,)
            if key in entries:
                raise ValueError(f"Ambiguous names {entries[key]} and {path}")
            if stat.S_ISDIR(info.st_mode):
                pending.append((path, key))
            elif not stat.S_ISREG(info.st_mode):
                raise ValueError(f"Unsupported special file {path}")
            elif patch and not parent and not name.endswith(".rpk"):
                continue  # root-level documentation is not game data
            entries[key] = path
    return entries


def script_name(key):
    """Match the java.game classpath in Jvm::bootstrap_classpath, including maps."""
    folder, name = key[:-1], key[-1]
    if name.endswith(".java") and folder[-1:] == ("src",):
        folder = folder[:-1]
    elif not name.endswith(".class"):
        return None
    if len(folder) == 3 and folder[:2] == ("sl", "scripts") and folder[2] != "src":
        return name
    if folder[:1] == ("maps",) and folder[-1:] == ("scripts",) and "src" not in folder:
        return name
    return None


def plan(source, patch):
    stock = inventory(source)
    marker = stock.get(("system", "scripts", "lang", "system.class"))
    if not marker or not marker.is_file():
        raise ValueError(f"Expected system/Scripts/lang/System.class under {source}")
    changes = inventory(patch, patch=True)
    if not any(path.is_file() for path in changes.values()):
        raise ValueError(f"No game files in {patch}")

    # A patch can move a class from Game into a domain or map folder. Do not
    # leave its old class or its recompilable source beside the replacement.
    replaced = {script_name(key) for key, path in changes.items() if path.is_file()} - {None}
    # Binary-only patches must also retire the old source, otherwise the
    # next compileAll can recreate the class in its original folder.
    replaced |= {name[:-6] + ".java" for name in replaced if name.endswith(".class")}
    result = {}
    scripts = {}
    for key, path in {**stock, **changes}.items():
        if key in stock and key in changes and stock[key].is_dir() != path.is_dir():
            raise ValueError(f"File and directory conflict between {stock[key]} and {path}")
        original = stock.get(key, path)
        parent = result[key[:-1]][0] if len(key) > 1 else Path()
        if path.is_file():
            name = script_name(key)
            if name in replaced and key not in changes:
                continue
            if name:
                # A source also reserves the .class it will create on
                # compileAll. A binary and its source must share one folder.
                stem, extension = name.rsplit(".", 1)
                folder = key[:-2] if extension == "java" else key[:-1]
                previous, other = scripts.setdefault(stem, (folder, path))
                if previous != folder:
                    raise ValueError(f"Duplicate script in {other} and {path}")
        result[key] = (parent / original.name, path)
    return list(result.values())


def prepare(source, patch, destination, check=False):
    source, patch = source.resolve(), patch.resolve()
    if os.path.lexists(destination):
        raise ValueError(f"Destination already exists at {destination}")
    target = destination.resolve()
    if source in target.parents or patch in target.parents:
        raise ValueError("Choose a destination outside both the source game and patch")
    items = plan(source, patch)
    if check:
        print(f"Checked {len(items)} entries. No files written.")
        return

    target.parent.mkdir(parents=True, exist_ok=True)
    # Copy bytes instead of linking or preserving read-only media permissions.
    # A failed copy leaves no half-installed folder that the engine could boot.
    with tempfile.TemporaryDirectory(prefix=".openslrr-", dir=target.parent) as temp:
        staging = Path(temp) / "game"
        staging.mkdir()
        for relative, path in items:
            out = staging / relative
            if path.is_dir():
                out.mkdir()
            else:
                shutil.copyfile(path, out)
        if os.path.lexists(target):
            raise ValueError(f"Destination already exists at {target}")
        # POSIX rename silently replaces an empty folder created since that
        # check. Claim the name with mkdir, which never reuses one, and rename
        # over the claim. Windows rename already refuses any existing path.
        claim = os.name != "nt"
        if claim:
            target.mkdir()
        try:
            staging.rename(target)
        except BaseException:
            if claim:
                with contextlib.suppress(OSError):
                    target.rmdir()  # keeps a folder that someone has filled
            raise
    print(f'Prepared {target}\nLaunch slrr_host --game --window --root "{target}"')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="SLRR 2.2.1 MWM game folder")
    parser.add_argument("destination", type=Path, help="new folder outside the game and patch")
    here = Path(__file__).resolve().parent
    default_patch = (here.parent if here.name == "scripts" else here) / "patch"
    parser.add_argument("--patch", type=Path, default=default_patch, help="matching OpenSLRR patch folder")
    parser.add_argument("--check", action="store_true", help="validate paths and script names without copying")
    args = parser.parse_args()
    try:
        prepare(args.source, args.patch, args.destination, args.check)
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    # A redirected Windows console can have a legacy encoding. Printing
    # the installed path must not turn a successful copy into a failure.
    sys.stdout.reconfigure(errors="backslashreplace")
    main()
