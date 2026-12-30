# Copyright (c) 2026, i2kiselev
# BSD 3-Clause License: see LICENSE in the repository root.
"""The Linux launcher package: its tarball's modes and owners, and its payload's line endings,
whichever system builds it."""
import importlib.util
from pathlib import Path
import subprocess
import tarfile
import tempfile
import unittest
import zipfile

ROOT = Path(__file__).resolve().parents[2]


def git(directory, *arguments):
    result = subprocess.run(['git', '-C', str(directory), *arguments], text=True,
                            capture_output=True, check=True)
    return result.stdout.strip()


def package_module():
    spec = importlib.util.spec_from_file_location('package_linux', ROOT / 'linux/package-launcher-linux.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def zipped(archive, files):
    with zipfile.ZipFile(archive, 'w', zipfile.ZIP_DEFLATED) as source:
        for name, data in files.items():
            source.writestr(name, data)


def contents(archive):
    with zipfile.ZipFile(archive) as source:
        return {name: source.read(name) for name in source.namelist()}


class LinuxTarballTest(unittest.TestCase):
    def setUp(self):
        self.module = package_module()
        self.temp = tempfile.TemporaryDirectory(prefix='fm4-package-linux-test-')
        self.addCleanup(self.temp.cleanup)
        folder = Path(self.temp.name) / self.module.FOLDER
        (folder / 'notices').mkdir(parents=True)
        (folder / 'FM4StaticRecompLauncher').write_bytes(b'launcher')
        (folder / 'add-to-app-menu.sh').write_bytes(b'#!/usr/bin/env bash\n')
        (folder / 'check-system.py').write_bytes(b'#!/usr/bin/env python3\n')
        (folder / 'notices/dotnet-THIRD-PARTY-NOTICES.txt').write_bytes(b'notices\n')
        self.archive = Path(self.temp.name) / 'package.tar.gz'
        self.module.pack(folder, self.archive)
        with tarfile.open(self.archive) as packed:
            self.members = {member.name: member for member in packed.getmembers()}

    def test_the_launcher_and_its_script_are_executable_and_the_rest_is_not(self):
        prefix = self.module.FOLDER + '/'
        self.assertEqual({name: member.mode for name, member in self.members.items()}, {
            self.module.FOLDER: 0o755,
            prefix + 'FM4StaticRecompLauncher': 0o755,
            prefix + 'add-to-app-menu.sh': 0o755,
            prefix + 'check-system.py': 0o644,
            prefix + 'notices': 0o755,
            prefix + 'notices/dotnet-THIRD-PARTY-NOTICES.txt': 0o644})

    def test_no_member_names_a_user(self):
        for member in self.members.values():
            self.assertEqual((member.uid, member.gid, member.uname, member.gname), (0, 0, 'root', 'root'))


class LinuxPayloadTest(unittest.TestCase):
    def setUp(self):
        self.module = package_module()
        self.temp = tempfile.TemporaryDirectory(prefix='fm4-package-linux-test-')
        self.addCleanup(self.temp.cleanup)

    def test_text_git_stores_with_lf_is_lf_whatever_the_working_tree_has(self):
        root = Path(self.temp.name) / 'repo'
        root.mkdir()
        git(root, 'init')
        git(root, 'config', 'core.autocrlf', 'false')
        (root / 'script.sh').write_bytes(b'#!/bin/sh\nexit 0\n')
        (root / 'fixture.txt').write_bytes(b'kept with CRLF\r\n')
        (root / 'blob.bin').write_bytes(b'\x00\r\nbinary\r\n')
        git(root, 'add', '.')
        git(root, '-c', 'user.name=Package Linux Test', '-c', 'user.email=test@example.invalid',
            'commit', '-m', 'fixture')
        # As a Windows working tree with core.autocrlf has them; Git leaves the binary alone.
        (root / 'script.sh').write_bytes(b'#!/bin/sh\r\nexit 0\r\n')
        (root / 'untracked.sh').write_bytes(b'#!/bin/sh\r\n')
        archive = Path(self.temp.name) / 'source.zip'
        zipped(archive, {path.name: path.read_bytes() for path in root.iterdir() if path.is_file()})
        self.module.lf_payload(archive, root)
        self.assertEqual(contents(archive), {
            'script.sh': b'#!/bin/sh\nexit 0\n',
            'fixture.txt': b'kept with CRLF\r\n',
            'blob.bin': b'\x00\r\nbinary\r\n',
            'untracked.sh': b'#!/bin/sh\r\n'})

    def test_the_repository_payload_is_lf_where_git_stores_lf(self):
        archive = Path(self.temp.name) / 'source.zip'
        self.module.upstream_packager().source_payload(archive)
        self.module.lf_payload(archive, self.module.ROOT)
        payload = contents(archive)
        for name in ('linux/patches/sdk-0001-fiber-destroy-other-thread.patch',
                     'linux/patches/sdk-0002-rumble-tuple-check.patch',
                     'linux/patches/sdk-0004-present-frame-aspect.patch',
                     'linux/patches/sdk-0005-fidelityfx-source.patch', 'linux/setup-linux.py',
                     'tools/setup-macos.py', 'src/fm4_app.h'):
            self.assertNotIn(b'\r\n', payload[name], name)


class LinuxNoticesTest(unittest.TestCase):
    def test_the_restored_packages_and_the_net_runtime_pack_contribute_their_notice_files(self):
        module = package_module()
        with tempfile.TemporaryDirectory() as directory:
            packages = Path(directory) / 'packages'
            files = {'skiasharp.nativeassets.linux/2.88.9/THIRD-PARTY-NOTICES.txt': b'skia',
                     'skiasharp.nativeassets.linux/2.88.9/skiasharp.nuspec': b'skipped',
                     'avalonia/11.3.22/LICENSE': b'mit',
                     'microsoft.netcore.app.runtime.linux-x64/8.0.32/THIRD-PARTY-NOTICES.TXT': b'dotnet'}
            for name, data in files.items():
                (packages / name).parent.mkdir(parents=True, exist_ok=True)
                (packages / name).write_bytes(data)
            notices = Path(directory) / 'notices'
            module.collect_notices(notices, dict(
                packageFolders={str(packages) + '/': {}},
                libraries={'SkiaSharp.NativeAssets.Linux/2.88.9': dict(path='skiasharp.nativeassets.linux/2.88.9'),
                           'Avalonia/11.3.22': dict(path='avalonia/11.3.22'),
                           'SkiaSharp/2.88.9': dict(path='skiasharp/2.88.9')},
                project=dict(frameworks={'net8.0': dict(downloadDependencies=[
                    dict(name='Microsoft.NETCore.App.Runtime.linux-x64', version='[8.0.32, 8.0.32')])})))
            self.assertEqual({path.relative_to(notices).as_posix(): path.read_bytes()
                              for path in notices.rglob('*') if path.is_file()}, {
                'skiasharp.nativeassets.linux/THIRD-PARTY-NOTICES.txt': b'skia',
                'avalonia/LICENSE': b'mit',
                'microsoft.netcore.app.runtime.linux-x64/THIRD-PARTY-NOTICES.TXT': b'dotnet'})


if __name__ == '__main__':
    unittest.main()
