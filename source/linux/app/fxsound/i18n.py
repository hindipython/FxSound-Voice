"""Tiny UI translations: one JSON per language in i18n/, English as fallback. AGPL-3.0."""
import json
import os

DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'i18n')
LANGS = {'en': 'English', 'ru': 'Русский', 'zh': '简体中文', 'es': 'Español', 'pt': 'Português',
         'de': 'Deutsch', 'fr': 'Français', 'ja': '日本語', 'tr': 'Türkçe', 'ar': 'العربية'}
_en, _cur, _code = {}, {}, 'en'


def _load(code):
    try:
        with open(os.path.join(DIR, code + '.json'), encoding='utf-8') as f:
            return json.load(f)
    except (OSError, ValueError):
        return {}  # missing or broken file: fall back to English


def detect():
    """First supported language from the usual locale variables, else English."""
    for var in ('LANGUAGE', 'LC_ALL', 'LC_MESSAGES', 'LANG'):
        for part in os.environ.get(var, '').split(':'):
            if part[:2].lower() in LANGS:
                return part[:2].lower()
    return 'en'


def use(code):
    global _en, _cur, _code
    _code = code if code in LANGS else 'en'
    _en = _en or _load('en')
    _cur = _load(_code) if _code != 'en' else _en


def current():
    return _code


def rtl():
    return _code == 'ar'


def t(key):
    return _cur.get(key) or _en.get(key) or key
