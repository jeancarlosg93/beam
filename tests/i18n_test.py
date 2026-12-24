#!/usr/bin/env python3
"""Every text shown to the operator is in every catalog, and nothing else is."""
import json
from pathlib import Path
import re
import unittest

SOURCE = Path(__file__).resolve().parents[1] / "src"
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
        for path in (SOURCE / "i18n").glob("*.json"):
            catalog = json.loads(path.read_text())
            with self.subTest(path.name):
                self.assertEqual(texts - set(catalog), set(), "not translated")
                self.assertEqual(set(catalog) - texts, set(), "no longer shown")

    def test_placeholders_survive_translation(self):
        for path in (SOURCE / "i18n").glob("*.json"):
            for text, translation in json.loads(path.read_text()).items():
                for form in translation.values() if isinstance(translation, dict) else [translation]:
                    with self.subTest(path.name, text=text):
                        self.assertEqual(sorted(re.findall(r"%(?:\d|n)", form)), sorted(re.findall(r"%(?:\d|n)", text)))


if __name__ == "__main__":
    unittest.main()
