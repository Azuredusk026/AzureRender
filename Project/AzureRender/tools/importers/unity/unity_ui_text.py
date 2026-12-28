"""Resolve localized strings from named columns of ScriptableObject records."""
from __future__ import annotations

import re


LOCALES = {"Ja": "ja", "En": "en", "ZhHans": "zh-Hans", "ZhHant": "zh-Hant",
           "Pt": "pt-BR", "Ko": "ko", "Ru": "ru"}


def translated(row, lang):
    order = (lang, "zh-Hans", "en") if lang.startswith("zh-") else (lang, "en", "zh-Hans")
    return next((row[key] for key in order if row.get(key)), next((v for v in row.values() if v), ""))


_TMP = re.compile(r'</(?:link|color)>|<(?:link|color)=[^<>]*>|<sprite\s+name="[^"]+"\s*/?>', re.I)


def localization_table(master_data):
    """Recognize ID/locale columns by structure, independent of asset names."""
    table = {}
    for asset in master_data:
        for obj in asset.get("objects", ()):
            for rows in obj.get("data", {}).values():
                if not isinstance(rows, list):
                    continue
                for row in rows:
                    if not isinstance(row, dict):
                        continue
                    key = row.get("ID")
                    if not isinstance(key, str) or not key or not LOCALES.keys() & row.keys():
                        continue
                    values = {lang: row[field] for field, lang in LOCALES.items() if field in row}
                    if not all(isinstance(v, str) for v in values.values()):
                        raise ValueError("Expected localizable text for " + key)
                    values = {lang: _TMP.sub("", text.replace("\ufeff", "")) for lang, text in values.items()}
                    if key in table and values != table[key]:
                        raise ValueError("Conflicting localization ID " + key)
                    table[key] = values
    return table


class LocalizedText:
    def __init__(self, options):
        self.enabled = "strings" in options or "locale" in options
        self.locale = options.get("locale", "zh-Hans")
        if self.locale not in LOCALES.values():
            raise ValueError("Unsupported UI locale")
        self.table = options.get("strings", {})
        locales = {self.locale, "en", "zh-Hans"}
        for row in self.table.values():
            locales.update(row)
        self.locales = [lang for lang in LOCALES.values() if lang in locales]
        self.labels = {}
        self.missing = set()

    def bind(self, target, text):
        if isinstance(text, dict):
            row = text
        elif text in self.table:
            row = self.table[text]
        elif self.enabled and re.fullmatch(r"ui_[a-zA-Z0-9_]+", text):
            self.missing.add(text)
            return ""
        else:
            return text
        localized = {}
        for lang in self.locales:
            value = translated(row, lang)
            if not isinstance(value, str):
                raise ValueError("Invalid UI translation for " + target)
            localized[lang] = value.replace("\\n", "\n").strip()
        if not localized[self.locale]:
            self.missing.add(str(text))
        self.labels[target] = localized
        return localized[self.locale]
