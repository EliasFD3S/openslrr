"""Exercise the setup CLI with generated files only."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

TOOL = Path(__file__).resolve().parents[1] / "scripts" / "prepare_game.py"


def put(root, name, data=b"stock"):
    path = root / name
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return path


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


if __name__ == "__main__":
    unittest.main()
