"""Exercise build/zmods.py with synthetic Blackfin symbols and the real firmware ABI."""
from pathlib import Path
import sys
from types import SimpleNamespace
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'src/build'))
import zmods


class Isolation(unittest.TestCase):
    def check_module(self, name, references=(), definitions=(), support=()):
        # Section zero means an undefined reference. Supply one read-only
        # descriptor so the real validator can check the symbol boundaries.
        def defined(names):
            return {'_' + symbol: (0, 0, 1) for symbol in names}

        adapter = SimpleNamespace(symbols=defined(support))
        dsp = SimpleNamespace(
            symbols={**defined(definitions), **{'_' + symbol: (0, 0, 0) for symbol in references}},
            sections=[(0, 0, 2, 0, 0, zmods.ZMOD_SIZE)],
            secname=lambda section: '.zmods',
        )
        with patch.object(zmods.image, 'Elf', side_effect=[adapter, dsp]), \
                patch.object(zmods, 'check_inputs'):
            zmods.isolate(Path(name), [Path('core.o')], [Path('adapter.o')])

    def test_module_io_and_adapter_are_available(self):
        self.check_module('example', ['fw_alloc', 'fw_button_down', 'fw_sine_table', 'read_asset'],
                          support=['read_asset'])

    def test_stock_call_is_rejected_even_if_listed_in_support(self):
        for support in ([], ['fw_screen_set']):
            with self.subTest(support=support), self.assertRaisesRegex(ValueError, 'stock references.*fw_screen_set'):
                self.check_module('example', ['fw_screen_set'], support=support)

    def test_exceptions_are_local_to_nam_and_conv(self):
        for module in ('nam', 'conv'):
            self.check_module(module, ['fw_free', 'memset'])
            with self.assertRaisesRegex(ValueError, 'stock references.*fw_edit_leave'):
                self.check_module(module, ['fw_edit_leave'])
        for symbol in ('fw_free', 'memset'):
            with self.assertRaisesRegex(ValueError, 'stock references.*' + symbol):
                self.check_module('slope', [symbol])

    def test_cannot_override_stock_or_adapter_symbols(self):
        for symbol in ('fw_alloc', 'fw_screen_set', 'read_asset'):
            with self.assertRaisesRegex(ValueError, 'overrides external symbol _' + symbol):
                self.check_module('example', definitions=[symbol], support=['read_asset'])

    def test_unrelated_dependency_is_rejected(self):
        with self.assertRaisesRegex(ValueError, 'references outside this module.*_unrelated'):
            self.check_module('example', ['unrelated'])


if __name__ == '__main__':
    unittest.main()
