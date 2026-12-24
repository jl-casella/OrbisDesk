"""Exercise the product recipe without running builders or downloading inputs."""
import importlib.util
from pathlib import Path
import unittest
from unittest.mock import Mock, patch

spec = importlib.util.spec_from_file_location('schannel_product', Path(__file__).with_name('build-product.py'))
product = importlib.util.module_from_spec(spec)
spec.loader.exec_module(product)


class SchannelBuildOrderTests(unittest.TestCase):
    def test_tls_dependencies_exist_before_unixlibs_and_bootstrap_link(self):
        for mode in ('cold', 'reuse'):
            for graphics_reused, wine_reused in ((False, False), (False, True), (True, False), (True, True)):
                if mode == 'cold' and (graphics_reused or wine_reused):
                    continue
                with self.subTest(cache_mode=mode, graphics_reused=graphics_reused, wine_reused=wine_reused):
                    self.check_build_order(mode, graphics_reused, wine_reused)

    def check_build_order(self, mode, graphics_reused, wine_reused):
        calls = []

        class BootstrapReached(Exception):
            pass

        def record(name, *args):
            calls.append((name, *args))
            if name == 'link-wine-boot':
                raise BootstrapReached

        with patch.multiple(product, require_clean_workspace=Mock(), prepare_sources=Mock(),
                            wine_prerequisites=Mock(), graphics_environment=Mock(return_value={}),
                            build_graphics=Mock(), build_wine=Mock(), step=Mock(),
                            ProductCache=Mock(return_value=Mock(use=Mock(side_effect=[graphics_reused, wine_reused]))),
                            python=record):
            with self.assertRaises(BootstrapReached):
                product.build('99.00', cache_mode=mode)
        self.assertEqual(calls.count(('build-steam-deps', '--target', 'ps4')), 1)
        deps = calls.index(('build-steam-deps', '--target', 'ps4'))
        self.assertLess(deps, calls.index(('build-unixlibs-ps4',)))
        self.assertLess(deps, calls.index(('link-wine-boot',)))


if __name__ == '__main__':
    unittest.main()
