"""Exercise the setup CLI with generated files only."""
import contextlib
import io
import os
from pathlib import Path
import shutil
import stat
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

TOOL = Path(__file__).resolve().parents[1] / "scripts" / "prepare_game.py"
sys.path.insert(0, str(TOOL.parent))
import prepare_game  # noqa: E402  (faults are injected in this process)


def put(root, name, data=b"stock"):
    path = root / name
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return path


def snapshot(root):
    """Record the mode of every entry and the bytes of every file."""
    result = {}
    for path in [root, *root.rglob("*")]:
        data = path.read_bytes() if path.is_file() else None
        result[path.relative_to(root).as_posix()] = (path.lstat().st_mode, data)
    return result


class PrepareGame(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory(prefix="OpenSLRR setup ")
        self.addCleanup(temp.cleanup)
        base = Path(temp.name)
        self.source = base / "Stock Game"
        self.patch = base / "patch"
        self.target = base / "New Game"
        self.marker = put(self.source, "SYSTEM/scripts/LANG/System.class")
        self.before = put(self.source, "SL/Scripts/Game/Garage.class")
        put(self.source, "SL/Scripts/Game/src/Garage.java")
        put(self.source, "SL/Scripts/Game/TestTrack.class")
        put(self.source, "SL/Scripts/Game/src/TestTrack.java")
        put(self.source, "SL/Scripts/Game/Init.class")
        put(self.source, "system_backup.rpk")
        put(self.source, "Save/Player/1", b"\x00save\xff")
        put(self.patch, "sl/scripts/garage/Garage.class", b"new")
        put(self.patch, "sl/scripts/garage/src/Garage.java", b"new source")
        put(self.patch, "maps/Test_Track/Scripts/testtrack.CLASS", b"new map")
        put(self.patch, "system/Scripts/lang/Math.class", b"math")
        put(self.patch, "parts.rpk", b"parts")
        put(self.patch, "README.md")

    def invoke(self, *args, error=None, env=None):
        cmd = [sys.executable, TOOL, self.source, self.target, "--patch", self.patch, *args]
        result = subprocess.run(cmd, capture_output=True, text=True, timeout=30, env=env)
        if error is None:
            self.assertEqual(result.returncode, 0, result.stderr)
        else:
            self.assertNotEqual(result.returncode, 0)
            self.assertIn(error, result.stderr)
            self.assertNotIn("Traceback", result.stderr)
        self.assertEqual(self.before.read_bytes(), b"stock")

    def test_unicode_directory_with_legacy_output(self):
        # A redirected Windows console can use a narrower code page than
        # the file system. A completed copy must still report success.
        self.target = self.target.parent / "Ω 車"
        self.invoke(env=dict(os.environ, PYTHONIOENCODING="ascii:strict"))
        self.assertEqual((self.target / "parts.rpk").read_bytes(), b"parts")

    def test_isolated_copy(self):
        self.invoke("--check")
        self.assertFalse(self.target.exists())
        self.invoke()
        self.assertEqual((self.target / "parts.rpk").read_bytes(), b"parts")
        self.assertEqual((self.target / "SYSTEM/scripts/LANG/Math.class").read_bytes(), b"math")
        self.assertFalse((self.target / "README.md").exists())
        self.assertFalse((self.target / "SL/Scripts/Game/Garage.class").exists())
        self.assertFalse((self.target / "SL/Scripts/Game/src/Garage.java").exists())
        self.assertFalse((self.target / "SL/Scripts/Game/TestTrack.class").exists())
        self.assertFalse((self.target / "SL/Scripts/Game/src/TestTrack.java").exists())
        self.assertEqual((self.target / "SL/Scripts/garage/Garage.class").read_bytes(), b"new")
        self.assertEqual((self.target / "SL/Scripts/Game/Init.class").read_bytes(), b"stock")
        self.assertEqual((self.target / "maps/Test_Track/Scripts/testtrack.CLASS").read_bytes(), b"new map")
        save = self.target / "Save/Player/1"
        self.assertEqual(save.read_bytes(), b"\x00save\xff")
        save.write_bytes(b"edited")
        self.assertEqual((self.source / "Save/Player/1").read_bytes(), b"\x00save\xff")
        self.invoke(error="already exists")
        self.assertEqual(save.read_bytes(), b"edited")

    def test_patch_source_without_binary_keeps_stock_class(self):
        put(self.patch, "sl/scripts/game/src/Init.java", b"new source")
        self.invoke()
        self.assertEqual((self.target / "SL/Scripts/Game/Init.class").read_bytes(), b"stock")
        self.assertEqual((self.target / "SL/Scripts/Game/src/Init.java").read_bytes(), b"new source")

    def test_moved_source_needs_matching_binary(self):
        # Compiling the copy would otherwise put Init.class in both folders.
        put(self.patch, "sl/scripts/scenes/src/Init.java", b"new source")
        self.invoke("--check", error="Duplicate script")
        self.assertFalse(self.target.exists())

    def test_same_class_from_two_sources(self):
        put(self.patch, "maps/Test_Track/Scripts/src/Guide.java")
        put(self.patch, "sl/scripts/scenes/src/Guide.java")
        self.invoke(error="Duplicate script")
        self.assertFalse(self.target.exists())

    def test_conflicting_script(self):
        put(self.source, "maps/Other/Scripts/init.class")
        self.invoke(error="Duplicate script")
        self.assertFalse(self.target.exists())

    def test_missing_game(self):
        self.marker.unlink()
        self.invoke(error="System.class")
        self.assertFalse(self.target.exists())

    def test_nested_target(self):
        self.target = self.source / "another game"
        self.invoke(error="outside")
        self.assertFalse(self.target.exists())

    def test_symlink(self):
        try:
            (self.patch / "parts").symlink_to(self.source, target_is_directory=True)
        except OSError:
            self.skipTest("directory symlinks are unavailable")
        self.invoke(error="link")
        self.assertFalse(self.target.exists())

    def test_case_collision(self):
        alias = self.source / "SYSTEM_BACKUP.RPK"
        if alias.exists():
            self.skipTest("case-insensitive volume")
        put(self.source, alias.name)
        self.invoke(error="Ambiguous")
        self.assertFalse(self.target.exists())

    def test_backup_cannot_supply_marker(self):
        self.marker.rename(self.marker.with_suffix(".class.bak"))
        put(self.patch, "system/Scripts/lang/System.class")
        self.invoke(error="System.class")

    def prepare(self):
        with contextlib.redirect_stdout(io.StringIO()):
            prepare_game.prepare(self.source, self.patch, self.target)

    @contextlib.contextmanager
    def during_copy(self, action):
        """Run action(partial output) in place of the copy halfway through staging."""
        files = [path for _, path in prepare_game.plan(self.source, self.patch) if path.is_file()]
        halfway = len(files) // 2
        self.assertGreater(halfway, 0)
        real, calls = prepare_game.shutil.copyfile, []

        def copyfile(source, out, **options):
            calls.append(out)
            if len(calls) == halfway + 1:
                action(Path(out))
            return real(source, out, **options)

        with mock.patch.object(prepare_game.shutil, "copyfile", copyfile):
            yield
        self.assertGreater(len(calls), halfway, "the fault was never injected")

    @contextlib.contextmanager
    def untouched(self):
        """Neither input may change, and nothing may be left beside the destination."""
        inputs = [snapshot(self.source), snapshot(self.patch)]
        siblings = set(self.target.parent.iterdir()) - {self.target}
        yield
        self.assertEqual([snapshot(self.source), snapshot(self.patch)], inputs)
        self.assertEqual(set(self.target.parent.iterdir()) - {self.target}, siblings)

    def assert_prepared(self):
        self.assertEqual((self.target / "SL/Scripts/garage/Garage.class").read_bytes(), b"new")
        self.assertEqual((self.target / "SL/Scripts/Game/Init.class").read_bytes(), b"stock")
        self.assertEqual((self.target / "Save/Player/1").read_bytes(), b"\x00save\xff")
        expected = {out.as_posix() for out, _ in prepare_game.plan(self.source, self.patch)}
        self.assertEqual(set(snapshot(self.target)) - {"."}, expected)

    def destination(self):
        """Identify whatever is at the destination, and its contents."""
        return self.target.stat().st_ino, snapshot(self.target)

    def fail_copy(self, out):
        staged = self.target.parent.glob(".openslrr-*/game/**/*")
        self.assertTrue(any(path.is_file() for path in staged))
        out.write_bytes(b"trunc")
        raise OSError("synthetic copy failure")

    def test_copy_failure_halfway(self):
        with self.untouched():
            with self.during_copy(self.fail_copy):
                with self.assertRaisesRegex(OSError, "synthetic copy failure"):
                    self.prepare()
            self.assertFalse(os.path.lexists(self.target))
            self.prepare()
        self.assert_prepared()

    def test_destination_appears_during_copy(self):
        def full_folder():
            put(self.target, "Save/Player/1", b"someone else's save")

        makers = {"full folder": full_folder, "empty folder": self.target.mkdir,
                  "file": lambda: self.target.write_bytes(b"someone else's file")}
        for kind, make in makers.items():
            with self.subTest(kind), self.untouched():
                appeared = []

                def appear(_):
                    make()
                    appeared.append(self.destination())

                with self.during_copy(appear):
                    with self.assertRaisesRegex(ValueError, "already exists"):
                        self.prepare()
                self.assertEqual([self.destination()], appeared)
                # Moving the other folder out of the way is enough to retry.
                other = self.target.with_name("Other Game")
                self.target.rename(other)
                self.prepare()
                self.assert_prepared()
                shutil.rmtree(self.target)
                if other.is_dir():
                    shutil.rmtree(other)
                else:
                    other.unlink()

    def test_empty_destination_appears_after_last_check(self):
        # POSIX rename replaces an empty folder without an error, so checking
        # for the destination first cannot protect one created just afterwards.
        real, checks, appeared = os.path.lexists, [], []
        # The last check uses the resolved path, which differs when the
        # temporary folder is behind a link, as on macOS.
        names = {self.target, self.target.resolve()}

        def lexists(path):
            found = real(path)
            if Path(path) in names:
                checks.append(found)
                if len(checks) == 2:
                    self.target.mkdir()
                    appeared.append(self.destination())
            return found

        with self.untouched():
            with mock.patch.object(prepare_game.os.path, "lexists", lexists):
                with self.assertRaises((OSError, ValueError)):
                    self.prepare()
            self.assertEqual([self.destination()], appeared)
            self.target.rmdir()
            self.prepare()
        self.assert_prepared()

    def test_final_rename_failure(self):
        def fail(staging, target):
            raise OSError("synthetic rename failure")

        def fill_then_rename(staging, target):
            put(target, "Save/Player/1", b"someone else's save")
            return os.rename(staging, target)

        with self.untouched():
            with mock.patch.object(prepare_game.Path, "rename", fail):
                with self.assertRaisesRegex(OSError, "synthetic rename failure"):
                    self.prepare()
            self.assertFalse(os.path.lexists(self.target))
            with mock.patch.object(prepare_game.Path, "rename", fill_then_rename):
                with self.assertRaises(OSError):
                    self.prepare()
            self.assertEqual((self.target / "Save/Player/1").read_bytes(), b"someone else's save")
            shutil.rmtree(self.target)
            self.prepare()
        self.assert_prepared()

    def test_read_only_source(self):
        # Installs copied from a disc or an archive can be read-only throughout.
        paths = [path for root in (self.source, self.patch) for path in [root, *root.rglob("*")]]
        for path in paths:
            self.addCleanup(path.chmod, stat.S_IMODE(path.stat().st_mode))
        for path in reversed(paths):
            path.chmod(0o555 if path.is_dir() else 0o444)
        with self.untouched():
            with self.during_copy(self.fail_copy):
                with self.assertRaisesRegex(OSError, "synthetic copy failure"):
                    self.prepare()
            self.assertFalse(os.path.lexists(self.target))
            self.invoke()
            self.assert_prepared()
            for path in [self.target, *self.target.rglob("*")]:
                self.assertTrue(path.stat().st_mode & stat.S_IWUSR, path)
            (self.target / "Save/Player/1").write_bytes(b"edited")
            put(self.target, "Save/Player/2", b"new save")


if __name__ == "__main__":
    unittest.main()
