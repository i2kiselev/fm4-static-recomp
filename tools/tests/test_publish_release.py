# Copyright (c) 2026, i2kiselev
# BSD 3-Clause License: see LICENSE in the repository root.
import hashlib
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import zipfile

from tools import publish_release as release


class PackageTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        for name in (release.FLATPAK, release.LINUX, release.MAC):
            (self.root / name).write_bytes(b'package')
            digest = hashlib.sha256(b'package').hexdigest()
            (self.root / (name + '.sha256')).write_text(f'{digest}  {name}\n')
        windows = self.root / 'windows'
        windows.mkdir()
        with zipfile.ZipFile(windows / release.WINDOWS, 'w') as archive:
            for name in release.UPDATES:
                archive.writestr(name, name)
        (windows / release.SUMS).write_text(''.join(
            f'{hashlib.sha256(n.encode()).hexdigest().upper()}  {n}\n' for n in release.UPDATES))

    def test_exact_assets_and_checksums(self):
        names = {release.FLATPAK, release.LINUX, release.MAC, release.WINDOWS}
        for preview in (True, False):
            if not preview:
                names.update(release.UPDATES)
            files = release.packages(self.root, preview)
            self.assertEqual(set(files), names | {release.SUMS})
            lines = (self.root / release.SUMS).read_text().splitlines()
            self.assertCountEqual(lines, [
                f'{hashlib.sha256(files[n][0].read_bytes()).hexdigest()}  {n}' for n in names])

    def test_missing_and_corrupt_packages_block_publication(self):
        (self.root / release.FLATPAK).write_bytes(b'wrong')
        with self.assertRaisesRegex(ValueError, 'Checksum mismatch'):
            release.packages(self.root, True)
        (self.root / release.FLATPAK).unlink()
        with self.assertRaises(ValueError):
            release.packages(self.root, False)

    def test_windows_mismatch(self):
        (self.root / 'windows' / release.SUMS).write_text('')
        with self.assertRaisesRegex(ValueError, 'Windows package mismatch'):
            release.packages(self.root, True)


class ReleaseTests(unittest.TestCase):
    tag = 'v0.4.0-linux-test.5'

    def setUp(self):
        self.releases = [
            dict(tag_name='v0.3.3', published_at='1', prerelease=False, draft=False),
            dict(tag_name='v0.4.0-linux-test.3', published_at='2', prerelease=True, draft=False),
            dict(tag_name='v0.4.0-linux-test.4', draft=True),
            dict(tag_name='v0.4.0-rc.1', published_at='3', prerelease=True, draft=False)]
        self.files = {'one': (Path('one'), 'sha256:1'), 'two': (Path('two'), 'sha256:2')}
        self.uploads = []
        self.updates = []
        self.fail = False
        self.sha = 'abc'
        self.enterContext(patch.object(release, 'api', self.api))
        self.log = self.enterContext(patch.object(release.subprocess, 'check_output',
                                                   return_value='12345678 Commit subject\n'))

    def api(self, endpoint, method='GET', *, data=None, upload=None):
        if endpoint.startswith('releases?'):
            return self.releases
        if endpoint.startswith('commits/'):
            return {'sha': self.sha}
        if endpoint == 'releases' and method == 'POST':
            self.releases.append(dict(data, assets=[], id=10, html_url='draft',
                                      author={'login': 'github-actions[bot]'}))
        draft = self.releases[-1]
        if upload:
            self.assertTrue(draft['draft'])
            self.assertEqual(endpoint, f'releases/10/assets?name={upload.name}')
            if self.fail and upload.name == 'two':
                raise TimeoutError
            self.uploads.append(upload.name)
            draft['assets'].append(dict(name=upload.name, digest=self.files[upload.name][1]))
        if method == 'PATCH':
            self.updates.append(data)
            draft.update(data)
        return draft

    def run_release(self):
        release.publish('owner/repo', self.tag, 'abc', self.files)

    def test_preview_baseline_and_first_preview(self):
        self.assertEqual(release.previous('v0.4.0-beta.1', self.releases), 'v0.3.3')
        self.run_release()
        body = self.releases[-1]['body']
        self.assertIn('compare/v0.4.0-linux-test.3...v0.4.0-linux-test.5', body)
        self.assertIn('Commit subject', body)
        self.assertEqual(self.updates, [dict(draft=False, prerelease=True, make_latest='false')])

    def test_stable_draft_preserves_manual_notes_on_retry(self):
        self.tag = 'v0.4.0'
        self.run_release()
        draft = self.releases[-1]
        self.assertTrue(draft['draft'])
        self.assertFalse(draft['prerelease'])
        self.assertEqual(draft['body'], '')
        draft['body'] = 'Manual notes'
        self.run_release()
        self.assertEqual(self.releases[-1]['body'], 'Manual notes')
        self.assertEqual(self.uploads, ['one', 'two'])
        self.assertFalse(self.updates)
        self.log.assert_not_called()

    def test_resume_after_failure_then_leave_published_release_alone(self):
        self.fail = True
        with self.assertRaises(TimeoutError):
            self.run_release()
        self.assertFalse(self.updates)
        self.fail = False
        self.run_release()
        self.run_release()
        self.assertEqual(self.uploads, ['one', 'two'])
        self.assertEqual(len(self.updates), 1)

    def test_conflicting_asset_stops_retry(self):
        self.fail = True
        with self.assertRaises(TimeoutError):
            self.run_release()
        self.releases[-1]['assets'][0]['digest'] = 'wrong'
        with self.assertRaisesRegex(ValueError, 'Conflicting draft asset'):
            self.run_release()
        self.assertFalse(self.updates)

    def test_manual_draft_is_untouched(self):
        self.releases.append(dict(tag_name=self.tag, draft=True, author={'login': 'maintainer'}))
        with self.assertRaisesRegex(ValueError, 'Conflicting draft'):
            self.run_release()
        self.assertFalse(self.uploads)
        self.assertFalse(self.updates)

    def test_wrong_digest_after_upload_blocks_publication(self):
        def corrupt(endpoint, *args, **kwargs):
            result = self.api(endpoint, *args, **kwargs)
            if endpoint == 'releases/10':
                result['assets'][0]['digest'] = 'wrong'
            return result
        with patch.object(release, 'api', corrupt), self.assertRaisesRegex(ValueError, 'Draft or tag'):
            self.run_release()
        self.assertFalse(self.updates)

    def test_moved_tag(self):
        self.sha = 'def'
        with self.assertRaisesRegex(ValueError, 'Tag no longer'):
            self.run_release()
        self.assertFalse(self.uploads)
