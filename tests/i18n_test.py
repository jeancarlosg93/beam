#!/usr/bin/env python3
"""Every text shown to the operator is in every catalog, and nothing else is.

Beam speaks the same languages in its window, the app menu and software centres.
"""
import json
from pathlib import Path
import re
import unittest
from xml.etree import ElementTree

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "src"
CATALOGS = {path.stem: path for path in sorted((SOURCE / "i18n").glob("*.json"))}
# CLDR's plural forms, as in Translator::pluralCategory; the others have one and other.
FORMS = {
    "ar": "zero one two few many other",
    **dict.fromkeys(("pl", "ru", "uk"), "one few many other"),
    **dict.fromkeys(("es", "fr", "it", "pt", "pt-BR"), "one many other"),
    **dict.fromkeys(("id", "ja", "ko", "vi", "zh-CN", "zh-TW"), "other"),
}
LITERALS = r'((?:"(?:[^"\\]|\\.)*"\s*)+)'


def shown():
    texts = set()
    for path in [*SOURCE.glob("*.qml"), *SOURCE.glob("*.cpp")]:
        for call in re.finditer(r"\b(?:qsTr|tr)\(\s*" + LITERALS, path.read_text()):
            texts.add(json.loads('"' + "".join(re.findall(r'"((?:[^"\\]|\\.)*)"', call[1])) + '"'))
    return texts


class CatalogTests(unittest.TestCase):
    def test_catalogs_are_complete(self):
        texts = shown()
        self.assertGreater(len(texts), 150)
        for path in CATALOGS.values():
            catalog = json.loads(path.read_text())
            with self.subTest(path.name):
                self.assertEqual(texts - set(catalog), set(), "not translated")
                self.assertEqual(set(catalog) - texts, set(), "no longer shown")

    def test_translations_keep_their_shape(self):
        for code, path in CATALOGS.items():
            for text, translation in json.loads(path.read_text()).items():
                counted = isinstance(translation, dict)
                with self.subTest(code, text=text):
                    self.assertEqual(counted, "%n" in text)
                    if counted:
                        self.assertEqual(set(translation), set(FORMS.get(code, "one other").split()))
                for form in translation.values() if counted else [translation]:
                    with self.subTest(code, text=text):
                        self.assertTrue(form)
                        self.assertEqual(form, form.strip())
                        self.assertEqual(sorted(re.findall(r"%(?:\d|n)", form)), sorted(re.findall(r"%(?:\d|n)", text)))
                        self.assertEqual(form.count("\n"), text.count("\n"))
                        self.assertEqual(form.endswith("…"), text.endswith("…"))

    def test_catalogs_are_compiled_in(self):
        listed = re.findall(r"<file>i18n/(.+?)\.json</file>", (SOURCE / "resources.qrc").read_text())
        self.assertEqual(sorted(listed), sorted(CATALOGS))

    def test_desktop_speaks_the_same_languages(self):
        languages = {code.replace("-", "_") for code in CATALOGS} - {"en"}
        entry = (ROOT / "pkgbuild/beam.desktop").read_text()
        for key in ("GenericName", "Comment", "Keywords"):
            with self.subTest(key):
                self.assertEqual(set(re.findall(rf"^{key}\[(.+?)\]=.", entry, re.M)), languages)
        lang = "{http://www.w3.org/XML/1998/namespace}lang"
        for name, tags in (("metainfo", ("summary", "p", "li", "caption")), ("mime", ("comment",))):
            root = ElementTree.parse(ROOT / f"pkgbuild/io.github.jeancarlosg93.beam.{name}.xml").getroot()
            for notes in root.findall("releases"):
                root.remove(notes)
            for parent in root.iter():
                translated = None
                for child in parent:
                    if child.tag.split("}")[-1] not in tags:
                        continue
                    if lang not in child.attrib:  # An English text; its translations follow it.
                        self.check(translated, languages)
                        translated = (child.text.strip(), set())
                    else:
                        self.assertTrue(child.text.strip())
                        translated[1].add(child.get(lang).replace("-", "_"))
                self.check(translated, languages)

    def check(self, translated, languages):
        if translated:
            with self.subTest(translated[0]):
                self.assertEqual(translated[1], languages)


if __name__ == "__main__":
    unittest.main()
