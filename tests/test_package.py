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

    def test_settings_match_the_program(self):
        source = (REPO / "src/platform/app.c").read_text(encoding="utf-8")
        table = {k: int(n) for k, n in re.findall(r'\{"(\w+)", "[^"]*", "[^"]*", V_\w+, (\d+),', source)}
        self.assertTrue(table)
        keys = set()
        for setting in self.m["settings"]:
            (key, default), = setting["defaults"].items()
            keys.add(key)
            values = [c["set"][key] for c in setting["choices"]]
            self.assertEqual(values, [str(i) for i in range(table[key])], key)
            self.assertIn(default, values, key)
            self.assertLessEqual(set(setting.get("when", {})), set(table), key)
        self.assertEqual(keys, set(table))
        self.assertIn('%ssettings.cfg", user', source)
        self.assertEqual(self.m["config"][0]["file"], [{"path": "{data}/user/settings.cfg"}])

    def test_play_opens_the_game_without_the_copy(self):
        self.assertEqual(self.m["start"]["opens"], "game")
        self.assertNotIn("{input:game}", json.dumps(self.m["start"]))
        self.assertTrue(self.m["prepare"]["keeps_copy"])
        self.assertIn("--game={input:game}", self.m["prepare"]["args"])

    def test_every_package_ships_it(self):
        for script in ("package.py", "package-linux.sh", "package-macos.sh"):
            self.assertIn("recomplauncher.json", (REPO / "scripts" / script).read_text(encoding="utf-8"), script)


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
