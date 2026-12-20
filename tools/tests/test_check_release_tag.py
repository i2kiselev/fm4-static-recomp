# Copyright (c) 2026, i2kiselev
# BSD 3-Clause License: see LICENSE in the repository root.
import unittest

from tools.check_release_tag import matches


class ReleaseTagTest(unittest.TestCase):
    def test_release_and_prereleases_of_the_configured_version(self):
        for suffix in ('', '-linux-test', '-rc.0', '-preview.12', '-01a'):
            self.assertTrue(matches('v1.2.3' + suffix, '1.2.3'), suffix)

    def test_wrong_version_and_invalid_prereleases(self):
        for tag in ('1.2.3', 'v1.2.30', 'v1.2.4-linux-test', 'v1.2.3-', 'v1.2.3-rc.',
                    'v1.2.3-rc..1', 'v1.2.3-rc.01', 'v1.2.3-a_b', 'v1.2.3-rc/1'):
            self.assertFalse(matches(tag, '1.2.3'), tag)
