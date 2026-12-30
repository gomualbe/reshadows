"""Every text the launcher writes has its four translations, drawable and with the same %-fields."""
import pathlib
import re
import unittest

SRC = pathlib.Path(__file__).resolve().parent.parent / "src" / "platform"
STR = r'"((?:[^"\\]|\\.)*)"'
# Names, technical values and debug words that stay as they are.
SAME = re.compile(r"ReShadows|Tenchu: Shadow Assassins  |STATIC RECOMP|^(Software|Controller( 2)?|GPU|Esc|Home|English|Français|Deutsch|Español|Italiano)")


def rows():
    text = (SRC / "i18n.c").read_text(encoding="utf-8")
    body = text[text.index("T[] = {"):text.index("static int g_lang")]
    body = re.sub(r"/\*.*?\*/", "", body)
    return [re.findall(STR, r) for r in re.findall(r'\{((?:\s*"(?:[^"\\]|\\.)*",?)+)\}', body)]


class I18n(unittest.TestCase):
    def test_rows_complete(self):
        r = rows()
        self.assertGreater(len(r), 80)
        self.assertEqual(len({x[0] for x in r}), len(r), "a text is there twice")
        for x in r:
            self.assertEqual(len(x), 5, x[0])
            for t in x:
                self.assertTrue(t.strip(), x[0])
                t.encode("latin-1")
                self.assertEqual(re.findall(r"%%|%\w", t), re.findall(r"%%|%\w", x[0]), t)

    def test_launcher_texts_known(self):
        known = {x[0] for x in rows()}
        app = (SRC / "app.c").read_text(encoding="utf-8")
        used = set()
        for m in re.finditer(r"(?:main_items|pause_items|LINE|TAB_NAMES|V_YESNO|V_SMOOTH|V_TEXF|V_ASP)\[\w*\] = \{(.*?)\};", app):
            used |= set(re.findall(STR, m[1]))
        for m in re.finditer(r'\{"\w+", ' + STR + ", " + STR + ", V_", app):
            used |= {m[1], m[2]}
        for m in re.finditer(r"\{NAV_\w+, ([^{}]*), \d\}", app):
            used |= set(re.findall(STR, m[1]))
        for line in app.splitlines():
            if re.search(r"\b(rs_text|text_mid|text_ctr|rs_tr)\(|\btitle = |\blbl = ", line) and "printf" not in line.replace("snprintf", ""):
                used |= set(re.findall(STR, line))
        used |= set(re.findall(r"return (?:fail|wrong)\(err, errn, " + STR, (SRC / "prepare.c").read_text(encoding="utf-8")))
        missing = {u for u in used if re.search(r"[^\W\d_]{2,}", u) and u not in known and not SAME.search(u)
                   and not u.startswith("%")}
        self.assertEqual({m for m in missing if m not in ("16:9", "21:9")}, set())
        self.assertGreater(len(used), 60)


if __name__ == "__main__":
    unittest.main()
