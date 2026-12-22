"""recomplauncher.json and the game-data guard of scripts/package.py."""
import json
import re
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "scripts"))
import package  # noqa: E402


class Manifest(unittest.TestCase):
    def setUp(self):
        self.text = (REPO / "recomplauncher.json").read_text(encoding="utf-8")
        self.m = json.loads(self.text)

    def test_only_known_placeholders(self):
        inputs = {f"{{input:{i['id']}}}" for i in self.m["inputs"]}
        self.assertLessEqual(set(re.findall(r"\{[a-z][^{}\"]*\}", self.text)), inputs | {"{data}", "{install}"})

    def test_everything_written_is_under_data(self):
        for path in [*self.m["prepare"]["done"], *self.m["saves"], *(x["path"] for x in self.m["folders"]["logs"])]:
            self.assertTrue(path.startswith("{data}/"), path)

    def test_paths_match_the_code(self):
        self.assertIn('"%s/user/", rl', (REPO / "src/platform/game.c").read_text(encoding="utf-8"))
        self.assertIn('"%s/prepared-%s", data, RS_VERSION', (REPO / "src/platform/prepare.c").read_text(encoding="utf-8"))
        self.assertEqual(self.m["prepare"]["done"], ["{data}/prepared-" + package.version()])

    def test_setup_and_play_use_the_same_program(self):
        self.assertEqual(self.m["prepare"]["program"], self.m["start"]["program"])


class Guard(unittest.TestCase):
    def check(self, name, data=b"x", hashes=()):
        with tempfile.TemporaryDirectory() as d:
            p = Path(d, name)
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_bytes(data)
            return package.problems(Path(d), set(hashes))

    def test_rejects_game_data(self):
        for name in ("game.iso", "a/BOOT.BIN", "PSP_GAME/x.txt", "boot_reloc.elf", "savedata/s.dat"):
            self.assertTrue(self.check(name), name)

    def test_rejects_a_renamed_game_file(self):
        digest = package.hashlib.sha256(b"game").hexdigest()
        self.assertTrue(self.check("harmless.txt", b"game", [digest]))

    def test_rejects_code_of_the_game(self):
        self.assertTrue(self.check("x.c", b"void psp_func_08804000(void) {"))
        self.assertTrue(self.check("code/game-1.dll"))

    def test_accepts_our_files(self):
        self.assertEqual(self.check("assets/fonts/Inter-Regular.ttf"), [])

    def test_rejects_an_empty_package(self):
        with tempfile.TemporaryDirectory() as d:
            self.assertTrue(package.problems(Path(d), set()))


if __name__ == "__main__":
    unittest.main()
