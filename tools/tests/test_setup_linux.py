# Copyright (c) 2026, i2kiselev
# BSD 3-Clause License: see LICENSE in the repository root.
"""The Linux setup script: its SDK patch across SDK pins, and the disc folder's spelling.

Local repositories only, never the network."""
import contextlib
import importlib.util
import io
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
FIBER_POSIX = 'src/core/fiber_posix.cpp'
# Fiber::Destroy() as the pinned SDK has it, and as SDK PR 13 changes it: the same fix as the Linux
# patch in another form (no report line, no new includes), which the patch's reverse check cannot match.
FIBER_WITHOUT_FIX = '''
#include <rex/thread/fiber.h>

#include <cassert>

namespace rex::thread {

void Fiber::SwitchTo(Fiber* target) {
  Fiber* from = tls_current_;
  tls_current_ = target;
  swapcontext(&from->context_, &target->context_);
}

void Fiber::Destroy() {
  // Thread fibers are destroyed from the owning thread itself.
  if (is_thread_fiber_) {
    tls_current_ = nullptr;
  } else {
    assert(this != tls_current_ && "Destroy called on the currently running fiber");
  }
'''
FIBER_WITH_PR13 = FIBER_WITHOUT_FIX.replace(
    '  // Thread fibers are destroyed from the owning thread itself.\n',
    '  // ~XThread runs on whichever host thread drops the last reference, so a thread fiber can be\n'
    '  // destroyed from another thread: only clear the current fiber if it is this one.\n',
).replace('    tls_current_ = nullptr;\n  } else {',
          '    if (tls_current_ == this) {\n      tls_current_ = nullptr;\n    }\n  } else {')
FIX_LINE = b'if (tls_current_ == this) {'


def git(directory, *arguments):
    result = subprocess.run(['git', '-C', str(directory), *arguments], text=True,
                            capture_output=True, check=True)
    return result.stdout.strip()


def commit(directory):
    git(directory, '-c', 'user.name=Setup Linux Test', '-c', 'user.email=test@example.invalid',
        'commit', '-am', 'fixture')


def setup_module():
    spec = importlib.util.spec_from_file_location('setup_linux', ROOT / 'linux/setup-linux.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class LinuxSdkPatchesTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix='fm4-setup-linux-test-')
        self.addCleanup(self.temp.cleanup)
        self.module = setup_module()
        self.root = Path(self.temp.name).resolve() / 'repo'
        self.origin = Path(self.temp.name) / 'origin'
        (self.root / 'config').mkdir(parents=True)
        self.origin.mkdir()
        git(self.origin, 'init')
        git(self.origin, 'config', 'core.autocrlf', 'false')
        (self.origin / FIBER_POSIX).parent.mkdir(parents=True)
        (self.origin / FIBER_POSIX).write_bytes(FIBER_WITHOUT_FIX.encode())
        (self.origin / 'CMakeLists.txt').write_text('cmake_minimum_required(VERSION 3.25)\n')
        git(self.origin, 'add', '.')
        commit(self.origin)
        # Git keeps the patch with LF; a Windows working tree has CRLF, which git apply refuses.
        self.patch = Path(self.temp.name) / 'sdk-0001-fiber-destroy-other-thread.patch'
        self.patch.write_bytes((ROOT / 'linux/patches' / self.patch.name).read_bytes().replace(b'\r\n', b'\n'))
        self.module.ROOT = self.root
        self.module.SDK_PATCHES = [self.patch]
        # Git checks out with LF, as on the build systems of Linux and macOS: a Windows checkout with
        # core.autocrlf has CRLF, and git apply refuses the patch there.
        environment = mock.patch.dict(os.environ, dict(
            GIT_CONFIG_COUNT='1', GIT_CONFIG_KEY_0='core.autocrlf', GIT_CONFIG_VALUE_0='false'))
        environment.start()
        self.addCleanup(environment.stop)
        os.environ.pop('FM4_SDK_ROOT', None)
        self.pin()

    def pin(self):
        sdk = dict(repository=self.origin.as_uri(), revision=git(self.origin, 'rev-parse', 'HEAD'))
        (self.root / 'config/macos-toolchain.json').write_text(json.dumps(dict(minimum_macos='14.0')))
        (self.root / 'config/release-toolchain.json').write_text(json.dumps(dict(sdk=sdk)))

    def linux_sdk(self):
        with contextlib.redirect_stdout(io.StringIO()):
            return self.module.linux_sdk()

    def test_the_pinned_sdk_gets_the_patch_on_every_run(self):
        sdk, identity = self.linux_sdk()
        self.assertEqual(Path(sdk).resolve().parent, (self.root / '.local/shiftglue-sdk-macos').resolve())
        self.assertIn(FIX_LINE, (sdk / FIBER_POSIX).read_bytes())
        self.assertIn(b'[linux-fiber] thread fiber destroyed from another thread', (sdk / FIBER_POSIX).read_bytes())
        self.assertEqual(identity['linux_patches'], [self.patch.name])
        again, repeated = self.linux_sdk()
        self.assertEqual((sdk, identity), (Path(again), repeated))
        self.assertIn(FIX_LINE, (again / FIBER_POSIX).read_bytes())

    def test_a_pin_that_took_sdk_pr_13_needs_no_patch(self):
        (self.origin / FIBER_POSIX).write_bytes(FIBER_WITH_PR13.encode())
        commit(self.origin)
        self.pin()
        sdk, identity = self.linux_sdk()
        self.assertEqual(identity['linux_patches'], [])
        self.assertEqual(git(sdk, 'status', '--porcelain'), '')
        self.assertIn(FIX_LINE, (sdk / FIBER_POSIX).read_bytes())

    def test_a_pin_that_took_the_patch_itself_needs_it_no_more(self):
        git(self.origin, 'apply', str(self.patch))
        commit(self.origin)
        self.pin()
        sdk, identity = self.linux_sdk()
        self.assertEqual(identity['linux_patches'], [])
        self.assertEqual(self.linux_sdk(), (sdk, identity))
        self.assertEqual(git(sdk, 'status', '--porcelain'), '')

    def test_a_patch_that_fits_neither_way_fails_with_its_name(self):
        (self.origin / FIBER_POSIX).write_bytes(b'some other fiber implementation\n')
        commit(self.origin)
        self.pin()
        with self.assertRaisesRegex(RuntimeError, 'sdk-0001-fiber-destroy-other-thread.patch'):
            self.linux_sdk()

    def test_an_sdk_without_the_patched_file_fails_with_the_patch_s_name_too(self):
        git(self.origin, 'rm', '-q', FIBER_POSIX)
        commit(self.origin)
        self.pin()
        with self.assertRaisesRegex(RuntimeError, 'sdk-0001-fiber-destroy-other-thread.patch'):
            self.linux_sdk()


    def test_only_game_builds_check_the_gpu_and_prepare_the_runtime_shader_cache(self):
        self.module.LOGS = self.root / '.local/logs'
        full = ['--game-root', str(self.root), '--cache-root', str(self.root / 'cache')]
        for arguments, checks in ((['--stage', 'tests'], 0),
                                  (['--stage', 'sdk'], 1),
                                  (['--stage', 'game', '--game-root', str(self.root)], 1),
                                  (full, 1),
                                  (['--stage', 'launcher-update', *full], 1)):
            with self.subTest(arguments=arguments), \
                    mock.patch.object(sys, 'argv', ['setup-linux.py', *arguments]), \
                    mock.patch.object(self.module, 'check_tools'), \
                    mock.patch.object(self.module, 'preflight') as preflight, \
                    mock.patch.object(self.module, 'stage_tests'), mock.patch.object(self.module, 'stage_game') as game, \
                    mock.patch.object(self.module, 'stage_sdk') as sdk, \
                    mock.patch.object(self.module, 'build_shader_cache', return_value='ready') as shaders, \
                    contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(self.module.main(), 0)
            self.assertEqual(preflight.call_count, checks, arguments)
            if checks:
                preflight.assert_called_once_with(arguments[1] if '--stage' in arguments else None)
            if '--cache-root' in arguments:
                sdk.assert_called_once()
                game.assert_called_once()
            if '--game-root' in arguments:
                cache = self.root / ('cache' if '--cache-root' in arguments else '.local/state/cache')
                shaders.assert_called_once_with([self.module.GAME_BUILD / 'fm4_static_recomp'],
                                                self.root, cache,
                                                self.module.LOGS / 'linux-shaders.log')
            else:
                shaders.assert_not_called()


class DiscFolderSpellingTest(unittest.TestCase):
    def test_a_disc_folder_spelled_MEDIA_is_reported_with_the_rename(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'MEDIA' / 'Shaders').mkdir(parents=True)
            (root / 'default.xex').write_bytes(b'x')
            warning = setup_module().spelling_warning(root)
            self.assertIn(str(root / 'MEDIA'), warning)
            self.assertIn('Media', warning)

    def test_the_manifest_spelling_and_a_folder_without_the_disc_raise_no_warning(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            module = setup_module()
            self.assertIsNone(module.spelling_warning(root))
            (root / 'Media').mkdir()
            self.assertIsNone(module.spelling_warning(root))


class CheckSystemTest(unittest.TestCase):
    def test_launcher_update_still_requires_both_roots(self):
        setup = setup_module()
        for option in ('--game-root', '--cache-root'):
            with self.subTest(option=option), contextlib.redirect_stderr(io.StringIO()), \
                    mock.patch.object(sys, 'argv', ['setup-linux.py', '--stage', 'launcher-update', option, 'folder']), \
                    self.assertRaises(SystemExit) as error:
                setup.main()
            self.assertEqual(error.exception.code, 2)

    def test_build_space_boundaries_use_the_checkout_and_only_the_requested_stage(self):
        setup = setup_module()
        checks = setup.check_system()
        with contextlib.ExitStack() as stack:
            stack.enter_context(mock.patch.object(setup, 'check_system', return_value=checks))
            stack.enter_context(mock.patch.object(checks, 'os_release', return_value={}))
            stack.enter_context(mock.patch.object(checks.shutil, 'which', return_value=True))
            stack.enter_context(mock.patch.object(checks, 'find_clang', return_value=('clang', 'clang++')))
            stack.enter_context(mock.patch.object(checks, 'has_library', return_value=True))
            gpu = stack.enter_context(mock.patch.object(checks, 'vulkan_gpus', return_value=['AMD']))
            stack.enter_context(mock.patch.object(checks.os, 'sysconf', create=True, side_effect=ValueError))
            usage = stack.enter_context(mock.patch.object(checks.shutil, 'disk_usage'))
            for stage, gib in ((None, 13), ('launcher-update', 5), ('sdk', 4), ('game', 4)):
                with self.subTest(stage=stage):
                    gpu.reset_mock()
                    usage.return_value.free = gib * 2**30 - 1
                    with self.assertRaisesRegex(setup.PreflightError, f'{gib-1}.9 GiB free .*needs {gib} GiB'):
                        setup.preflight(stage)
                    usage.assert_called_with(ROOT)
                    usage.return_value.free += 1
                    setup.preflight(stage)
                    self.assertEqual(gpu.call_count, 0 if stage == 'sdk' else 2)

    def test_arch_does_not_require_drivers_for_other_gpus(self):
        packages = setup_module().check_system().DISTROS['arch']['packages']
        self.assertTrue({'vulkan-radeon', 'vulkan-intel'}.isdisjoint(packages))
        self.assertIn('vulkan-tools', packages)

    def test_unknown_distro_accepts_versioned_clang_and_still_requires_a_compiler(self):
        checks = setup_module().check_system()
        with mock.patch.object(checks, 'os_release', return_value={}), \
                mock.patch.object(checks.shutil, 'which', side_effect=lambda name: name != 'clang'), \
                mock.patch.object(checks, 'find_clang', return_value=('clang-20', 'clang++-20')) as clang, \
                mock.patch.object(checks, 'has_library', return_value=True), \
                mock.patch.object(checks, 'vulkan_gpus', return_value=['AMD']), \
                mock.patch.object(checks.os, 'sysconf', create=True, side_effect=ValueError), \
                mock.patch.object(checks.shutil, 'disk_usage', return_value=mock.Mock(free=100 * 2**30)):
            self.assertEqual(checks.check()[0], [])
            clang.return_value = None
            self.assertIn('clang++', checks.check()[0][0])


    def test_steam_os_and_bazzite_are_read_only_and_the_families_they_descend_from_are_not(self):
        spec = importlib.util.spec_from_file_location('check_system', ROOT / 'linux/check-system.py')
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        self.assertTrue(module.read_only(dict(ID='steamos', ID_LIKE='arch')))
        self.assertTrue(module.read_only(dict(ID='bazzite', ID_LIKE='fedora')))
        self.assertTrue(module.read_only(dict(ID='fedora', VARIANT_ID='bazzite', ID_LIKE='fedora')))
        self.assertFalse(module.read_only(dict(ID='arch')))
        self.assertFalse(module.read_only(dict(ID='fedora')))
        self.assertFalse(module.read_only({}))


if __name__ == '__main__':
    unittest.main()
