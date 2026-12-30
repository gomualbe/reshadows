"""The translated READMEs keep up with README.md: same downloads, links, commands and releases."""
import re
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]


def facts(text):
    links = [x for x in re.findall(r"\]\(([^)]+)\)", text) if "shields.io" not in x and not x.startswith("README")]
    return sorted(links), sorted(re.findall(r"`[^`]+`", text)), re.findall(r"^\| \**(v[\d.]+)", text, re.M)


class Readmes(unittest.TestCase):
    def test_translations_match(self):
        english = (REPO / "README.md").read_text(encoding="utf-8").split("## Developers")[0]
        for lang in ("fr", "de", "es", "it"):
            with self.subTest(lang=lang):
                text = (REPO / f"README.{lang}.md").read_text(encoding="utf-8")
                self.assertEqual(facts(text), facts(english))
                self.assertIn(f"(README.{lang}.md)", english)


if __name__ == "__main__":
    unittest.main()
