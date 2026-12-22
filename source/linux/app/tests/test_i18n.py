import json
import os
import sys
import unittest
from unittest import mock

sys.path.insert(0, os.path.join(os.path.dirname(__file__), '..'))
from fxsound import i18n  # noqa: E402


class I18nTest(unittest.TestCase):
    def test_every_language_has_every_key(self):
        en = json.load(open(os.path.join(i18n.DIR, 'en.json'), encoding='utf-8'))
        for code in i18n.LANGS:
            path = os.path.join(i18n.DIR, code + '.json')
            if not os.path.exists(path):
                self.fail('missing translation ' + code)
            data = json.load(open(path, encoding='utf-8'))
            self.assertEqual(set(data), set(en), code)
            self.assertTrue(all(isinstance(v, str) and v.strip() for v in data.values()), code)

    def test_detect(self):
        for env, want in (({'LANG': 'ru_RU.UTF-8'}, 'ru'), ({'LANGUAGE': 'xx:de', 'LANG': 'C'}, 'de'),
                          ({'LANG': 'C.UTF-8'}, 'en'), ({}, 'en')):
            with mock.patch.dict(os.environ, env, clear=True):
                self.assertEqual(i18n.detect(), want, env)

    def test_fallback(self):
        i18n.use('nope')
        self.assertEqual(i18n.current(), 'en')
        self.assertEqual(i18n.t('power'), 'Power')
        self.assertEqual(i18n.t('no.such.key'), 'no.such.key')
        i18n.use('ru')
        self.assertEqual(i18n.t('power'), 'Питание')


if __name__ == '__main__':
    unittest.main()
